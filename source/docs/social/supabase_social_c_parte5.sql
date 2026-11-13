-- PS Play Social C - PARTE 5 di 7. Esegui le parti IN ORDINE (1, 2, 3...): SQL Editor > New query > incolla > Run.
-- Ogni parte si puo' rieseguire. Alla fine di ogni parte compare una riga 'parte 5 ok'.

create or replace function public.share_delete(p_share uuid) returns void
language plpgsql security definer set search_path = public as $$
declare s public.shares;
begin
  select * into s from public.shares where id = p_share;
  if s.id is null then return; end if;
  if not (s.owner = auth.uid() or (s.group_id is not null and public.is_group_mod(s.group_id)) or public.is_mod()) then raise exception 'not allowed'; end if;
  delete from public.shares where id = p_share;
end $$;
grant execute on function public.share_delete(uuid) to authenticated;

-- the files PS Play has to delete through the Storage API: its own, or all of them for a moderator
create or replace function public.my_trash() returns table (bucket text, path text)
language sql stable security definer set search_path = public as $$
  select t.bucket, t.path from public.share_trash t where t.owner = auth.uid() or public.is_mod() order by t.created_at limit 200;
$$;
create or replace function public.trash_done(p_paths text[]) returns void
language sql security definer set search_path = public as $$
  delete from public.share_trash where path = any(coalesce(p_paths, '{}')) and (owner = auth.uid() or public.is_mod());
$$;
grant execute on function public.my_trash(), public.trash_done(text[]) to authenticated;

-- storage rules: one object per share ('<id>/file'), written once, before it is confirmed; read by who can see the share
insert into storage.buckets (id, name, public) values ('shared', 'shared', false) on conflict do nothing;
update storage.buckets set file_size_limit = 4 * 1024 * 1024 where id in ('shared', 'userdata');
drop policy if exists "shared write own" on storage.objects;
create policy "shared write own" on storage.objects for insert to authenticated
  with check (bucket_id = 'shared' and exists (select 1 from public.shares s where name = s.id::text || '/file' and s.owner = auth.uid() and not s.verified));
drop policy if exists "shared read visible" on storage.objects;
create policy "shared read visible" on storage.objects for select to authenticated
  using (bucket_id = 'shared' and exists (select 1 from public.shares s where s.id::text = (storage.foldername(name))[1]
         and (s.verified or s.owner = auth.uid()) and (s.group_id is null or public.is_member(s.group_id) or public.is_mod())));
drop policy if exists "shared delete own" on storage.objects;
create policy "shared delete own" on storage.objects for delete to authenticated
  using (bucket_id = 'shared' and (public.is_mod()
         or exists (select 1 from public.shares s where s.id::text = (storage.foldername(name))[1] and s.owner = auth.uid())
         or exists (select 1 from public.share_trash t where t.path = (storage.foldername(name))[1] || '/' and t.owner = auth.uid())));

-- ============================================================ 4) chat: replies, files in the chat, reactions, pinned message, slow mode, mute
alter table public.messages add column if not exists reply_to bigint;
alter table public.messages add column if not exists share_id uuid references public.shares (id) on delete set null;

create or replace function public.msg_rate() returns trigger language plpgsql security definer set search_path = public as $$
declare slow int; last timestamptz;
begin
  if (select count(*) from public.messages where user_id = new.user_id and created_at > now() - interval '10 seconds') >= 5 then
    raise exception 'slow down';
  end if;
  if new.group_id is not null then
    if exists (select 1 from public.group_members where group_id = new.group_id and user_id = new.user_id and muted_until > now()) then
      raise exception 'muted';
    end if;
    select slow_seconds into slow from public.groups where id = new.group_id;
    if coalesce(slow, 0) > 0 and public.group_rank(new.group_id, new.user_id) < 2 then
      select max(created_at) into last from public.messages where group_id = new.group_id and user_id = new.user_id;
      if last is not null and last > now() - make_interval(secs => slow) then
        raise exception 'slow:%', greatest(1, ceil(extract(epoch from (last + make_interval(secs => slow) - now())))::int);
      end if;
    end if;
  end if;
  if new.reply_to is not null and not exists (select 1 from public.messages m where m.id = new.reply_to and m.group_id is not distinct from new.group_id) then
    new.reply_to := null;
  end if;
  if new.share_id is not null and not exists (select 1 from public.shares s where s.id = new.share_id and s.group_id is not distinct from new.group_id) then
    new.share_id := null;
  end if;
  return new;
end $$;

create or replace function public.on_message_reply() returns trigger language plpgsql security definer set search_path = public as $$
declare u uuid;
begin
  if new.reply_to is not null then
    select user_id into u from public.messages where id = new.reply_to;
    perform public.notify(u, 'reply', new.user_id, new.group_id, null, new.body);
  end if;
  return new;
end $$;
drop trigger if exists message_reply on public.messages;
create trigger message_reply after insert on public.messages for each row execute function public.on_message_reply();

create table if not exists public.message_reactions (
  message_id bigint not null references public.messages (id) on delete cascade,
  user_id uuid not null references public.profiles (id) on delete cascade,
  kind text not null check (kind in ('heart', 'star', 'up', 'laugh')),
  created_at timestamptz not null default now(),
  primary key (message_id, user_id, kind)
);
alter table public.message_reactions enable row level security;

create or replace function public.can_read_room(g uuid) returns boolean language sql stable security definer set search_path = public as $$
  select public.can_social() and (g is null or public.is_member(g) or public.is_mod());
$$;

-- true = the reaction is on now
create or replace function public.react(p_message bigint, p_kind text) returns boolean
language plpgsql security definer set search_path = public as $$
declare g uuid; found_it boolean;
begin
  select group_id into g from public.messages where id = p_message and not deleted;
  if not found or not public.can_read_room(g) then raise exception 'not found'; end if;
  delete from public.message_reactions where message_id = p_message and user_id = auth.uid() and kind = p_kind;
  get diagnostics found_it = row_count;
  if found_it then return false; end if;
  insert into public.message_reactions (message_id, user_id, kind) values (p_message, auth.uid(), p_kind);
  return true;
end $$;
grant execute on function public.react(bigint, text) to authenticated;

-- a room's messages with everything the chat draws: the reply's snippet, the shared file, the reactions ("heart:3,star:1")
create or replace function public.room_messages(p_group uuid default null, p_after bigint default 0, p_limit int default 60)
returns table (id bigint, user_id uuid, username text, avatar_v bigint, body text, created_at timestamptz, reply_to bigint, reply_user text,
               reply_body text, share_id uuid, share_kind text, share_title text, share_size bigint, reactions text, my_reactions text)
language sql stable security definer set search_path = public as $$
  select * from (
    select m.id as mid, m.user_id as muid, p.username as uname, p.avatar_v as av, m.body as mbody, m.created_at as mat,
           m.reply_to as rto, rp.username as runame, left(r.body, 90) as rbody,
           s.id as sid, s.kind as skind, s.title as stitle, s.size as ssize,
           (select string_agg(x.kind || ':' || x.n, ',') from (select mr.kind, count(*) n from public.message_reactions mr
             where mr.message_id = m.id group by mr.kind order by mr.kind) x) as reac,
           (select string_agg(mr.kind, ',') from public.message_reactions mr where mr.message_id = m.id and mr.user_id = auth.uid()) as myreac
    from public.messages m
    join public.profiles p on p.id = m.user_id
    left join public.messages r on r.id = m.reply_to
    left join public.profiles rp on rp.id = r.user_id
    left join public.shares s on s.id = m.share_id and s.verified and (s.expires_at is null or s.expires_at > now())
    where m.group_id is not distinct from p_group and not m.deleted and m.id > coalesce(p_after, 0) and public.can_read_room(p_group)
      and not exists (select 1 from public.blocks b where b.blocker = auth.uid() and b.blocked = m.user_id)
    order by m.id desc
    limit least(greatest(coalesce(p_limit, 60), 1), 150)
  ) t order by t.mid;
$$;
grant execute on function public.room_messages(uuid, bigint, int) to authenticated;
select 'parte 5 di 7 ok' as risultato;
