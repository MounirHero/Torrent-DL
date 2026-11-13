-- PS Play Social b50 - PARTE 2 di 4: 2 amici e notifiche
-- Esegui le parti in ordine: 1, 2, 3, 4. Ognuna si puo' rieseguire.

create or replace function public.friend_request_name(p_name text) returns text
language plpgsql security definer set search_path = public as $$
declare u uuid;
begin
  select id into u from public.profiles where lower(username) = lower(trim(p_name));
  if u is null then raise exception 'user not found'; end if;
  return public.friend_request(u);
end $$;

grant execute on function public.friend_request_name(text) to authenticated;

create table if not exists public.notifications (
  id bigint generated always as identity primary key,
  user_id uuid not null references public.profiles (id) on delete cascade,     -- who gets it
  kind text not null,          -- friend_request, friend_accept, group_join, mention, comment, like
  actor uuid references public.profiles (id) on delete cascade,
  group_id uuid references public.groups (id) on delete cascade,
  post_id bigint,
  body text check (char_length(body) <= 160),
  read boolean not null default false,
  created_at timestamptz not null default now()
);

create index if not exists notifications_user on public.notifications (user_id, id desc);

alter table public.notifications enable row level security;

drop policy if exists "own notifications" on public.notifications;

create policy "own notifications" on public.notifications for select to authenticated using (user_id = auth.uid());

create or replace function public.notify(p_user uuid, p_kind text, p_actor uuid, p_group uuid, p_post bigint, p_body text) returns void
language plpgsql security definer set search_path = public as $$
begin
  if p_user is null or p_user = p_actor then return; end if;
  if exists (select 1 from public.blocks where blocker = p_user and blocked = p_actor) then return; end if;
  insert into public.notifications (user_id, kind, actor, group_id, post_id, body) values (p_user, p_kind, p_actor, p_group, p_post, left(p_body, 160));
end $$;

revoke execute on function public.notify(uuid, text, uuid, uuid, bigint, text) from public, anon, authenticated;

create or replace function public.on_friendship() returns trigger language plpgsql security definer set search_path = public as $$
begin
  if tg_op = 'INSERT' and not new.accepted then
    perform public.notify(case when new.requested_by = new.a then new.b else new.a end, 'friend_request', new.requested_by, null, null, null);
  elsif tg_op = 'UPDATE' and new.accepted and not old.accepted then
    perform public.notify(new.requested_by, 'friend_accept', case when new.requested_by = new.a then new.b else new.a end, null, null, null);
  end if;
  return new;
end $$;

drop trigger if exists friendship_notify on public.friendships;

create trigger friendship_notify after insert or update on public.friendships for each row execute function public.on_friendship();

create or replace function public.on_group_join() returns trigger language plpgsql security definer set search_path = public as $$
declare g public.groups;
begin
  select * into g from public.groups where id = new.group_id;
  if g.id is not null and not g.is_dm and new.user_id <> g.owner then perform public.notify(g.owner, 'group_join', new.user_id, g.id, null, g.name); end if;
  return new;
end $$;

drop trigger if exists group_join_notify on public.group_members;

create trigger group_join_notify after insert on public.group_members for each row execute function public.on_group_join();

create or replace function public.on_message_mention() returns trigger language plpgsql security definer set search_path = public as $$
declare m text; u uuid;
begin
  for m in select distinct (regexp_matches(new.body, '@([A-Za-z0-9_]{3,20})', 'g'))[1] limit 5 loop
    select id into u from public.profiles where lower(username) = lower(m);
    if u is not null and (new.group_id is null or exists (select 1 from public.group_members where group_id = new.group_id and user_id = u)) then
      perform public.notify(u, 'mention', new.user_id, new.group_id, null, new.body);
    end if;
  end loop;
  return new;
end $$;

drop trigger if exists message_mention on public.messages;

create trigger message_mention after insert on public.messages for each row execute function public.on_message_mention();

create or replace function public.my_notifications(p_limit int default 40)
returns table (id bigint, kind text, actor uuid, actor_name text, actor_avatar_v bigint, group_id uuid, group_name text, post_id bigint, body text, read boolean, created_at timestamptz)
language sql stable security definer set search_path = public as $$
  select n.id, n.kind, n.actor, p.username, p.avatar_v, n.group_id, g.name, n.post_id, n.body, n.read, n.created_at
  from public.notifications n
  left join public.profiles p on p.id = n.actor
  left join public.groups g on g.id = n.group_id
  where n.user_id = auth.uid()
  order by n.id desc limit least(greatest(coalesce(p_limit, 40), 1), 100);
$$;

grant execute on function public.my_notifications(int) to authenticated;

create or replace function public.notifications_read(p_upto bigint default null) returns void
language sql security definer set search_path = public as $$
  update public.notifications set read = true where user_id = auth.uid() and not read and (p_upto is null or id <= p_upto);
$$;

grant execute on function public.notifications_read(bigint) to authenticated;
