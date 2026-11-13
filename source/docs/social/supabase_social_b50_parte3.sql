-- PS Play Social b50 - PARTE 3 di 4: 3 non letti e bacheca
-- Esegui le parti in ordine: 1, 2, 3, 4. Ognuna si puo' rieseguire.

create table if not exists public.chat_reads (
  user_id uuid not null references public.profiles (id) on delete cascade,
  room text not null,          -- a group id, or 'global'
  last_id bigint not null default 0,
  primary key (user_id, room)
);

alter table public.chat_reads enable row level security;

drop policy if exists "own reads" on public.chat_reads;

create policy "own reads" on public.chat_reads for select to authenticated using (user_id = auth.uid());

create or replace function public.mark_read(p_group uuid, p_last bigint) returns void
language sql security definer set search_path = public as $$
  insert into public.chat_reads (user_id, room, last_id) values (auth.uid(), coalesce(p_group::text, 'global'), p_last)
  on conflict (user_id, room) do update set last_id = greatest(public.chat_reads.last_id, excluded.last_id);
$$;

grant execute on function public.mark_read(uuid, bigint) to authenticated;

create or replace function public.my_unread()
returns table (room text, unread int)
language sql stable security definer set search_path = public as $$
  select coalesce(m.group_id::text, 'global'),
         least(count(*), 99)::int
  from public.messages m
  left join public.chat_reads r on r.user_id = auth.uid() and r.room = coalesce(m.group_id::text, 'global')
  where not m.deleted and m.user_id <> auth.uid() and m.created_at > now() - interval '30 days'
    and m.id > coalesce(r.last_id, 0)
    and (m.group_id is null or exists (select 1 from public.group_members gm where gm.group_id = m.group_id and gm.user_id = auth.uid()))
    and (m.group_id is not null or r.last_id is not null)
  group by 1
  union all
  select 'notifications', least(count(*), 99)::int from public.notifications where user_id = auth.uid() and not read
  union all
  select 'requests', count(*)::int from public.friendships f where auth.uid() in (f.a, f.b) and not f.accepted and f.requested_by <> auth.uid();
$$;

grant execute on function public.my_unread() to authenticated;

create table if not exists public.posts (
  id bigint generated always as identity primary key,
  user_id uuid not null default auth.uid() references public.profiles (id) on delete cascade,
  body text not null check (char_length(body) between 1 and 500),
  is_public boolean not null default true,       -- false = only friends
  created_at timestamptz not null default now(),
  deleted boolean not null default false
);

create index if not exists posts_time on public.posts (created_at desc);

alter table public.posts enable row level security;

create table if not exists public.post_likes (
  post_id bigint not null references public.posts (id) on delete cascade,
  user_id uuid not null references public.profiles (id) on delete cascade,
  primary key (post_id, user_id)
);

alter table public.post_likes enable row level security;

create table if not exists public.post_comments (
  id bigint generated always as identity primary key,
  post_id bigint not null references public.posts (id) on delete cascade,
  user_id uuid not null references public.profiles (id) on delete cascade,
  body text not null check (char_length(body) between 1 and 300),
  created_at timestamptz not null default now()
);

create index if not exists post_comments_post on public.post_comments (post_id, id);

alter table public.post_comments enable row level security;

create or replace function public.is_friend(p_user uuid) returns boolean language sql stable security definer set search_path = public as $$
  select exists (select 1 from public.friendships where a = least(auth.uid(), p_user) and b = greatest(auth.uid(), p_user) and accepted);
$$;

create or replace function public.post_create(p_body text, p_public boolean default true) returns bigint
language plpgsql security definer set search_path = public as $$
declare i bigint;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  if char_length(trim(coalesce(p_body, ''))) = 0 then raise exception 'write something'; end if;
  if (select count(*) from public.posts where user_id = auth.uid() and created_at > now() - interval '10 minutes') >= 5 then raise exception 'too many posts - wait a few minutes'; end if;
  insert into public.posts (user_id, body, is_public) values (auth.uid(), left(trim(p_body), 500), coalesce(p_public, true)) returning id into i;
  return i;
end $$;

grant execute on function public.post_create(text, boolean) to authenticated;

create or replace function public.post_delete(p_post bigint) returns void language sql security definer set search_path = public as $$
  update public.posts set deleted = true where id = p_post and (user_id = auth.uid() or public.is_mod());
$$;

grant execute on function public.post_delete(bigint) to authenticated;

create or replace function public.post_like(p_post bigint) returns boolean   -- true = liked now, false = removed
language plpgsql security definer set search_path = public as $$
declare au uuid;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  if exists (select 1 from public.post_likes where post_id = p_post and user_id = auth.uid()) then
    delete from public.post_likes where post_id = p_post and user_id = auth.uid();
    return false;
  end if;
  insert into public.post_likes (post_id, user_id) values (p_post, auth.uid());
  select user_id into au from public.posts where id = p_post;
  if not exists (select 1 from public.notifications where user_id = au and kind = 'like' and post_id = p_post and actor = auth.uid()) then
    perform public.notify(au, 'like', auth.uid(), null, p_post, null);
  end if;
  return true;
end $$;

grant execute on function public.post_like(bigint) to authenticated;

create or replace function public.comment_create(p_post bigint, p_body text) returns bigint
language plpgsql security definer set search_path = public as $$
declare i bigint; au uuid;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  select user_id into au from public.posts where id = p_post and not deleted;
  if au is null then raise exception 'post not found'; end if;
  if (select count(*) from public.post_comments where user_id = auth.uid() and created_at > now() - interval '1 minute') >= 6 then raise exception 'slow down a little'; end if;
  insert into public.post_comments (post_id, user_id, body) values (p_post, auth.uid(), left(trim(p_body), 300)) returning id into i;
  perform public.notify(au, 'comment', auth.uid(), null, p_post, p_body);
  return i;
end $$;

grant execute on function public.comment_create(bigint, text) to authenticated;

create or replace function public.feed(p_before bigint default null, p_limit int default 30, p_only_friends boolean default false)
returns table (id bigint, user_id uuid, username text, avatar_v bigint, body text, created_at timestamptz, likes int, comments int, liked boolean, mine boolean)
language sql stable security definer set search_path = public as $$
  select po.id, po.user_id, pr.username, pr.avatar_v, po.body, po.created_at,
         (select count(*) from public.post_likes l where l.post_id = po.id)::int,
         (select count(*) from public.post_comments c where c.post_id = po.id)::int,
         exists (select 1 from public.post_likes l where l.post_id = po.id and l.user_id = auth.uid()),
         po.user_id = auth.uid()
  from public.posts po join public.profiles pr on pr.id = po.user_id
  where not po.deleted and public.can_social()
    and (p_before is null or po.id < p_before)
    and (po.user_id = auth.uid() or public.is_friend(po.user_id) or (po.is_public and not coalesce(p_only_friends, false)))
    and not exists (select 1 from public.blocks b where b.blocker = auth.uid() and b.blocked = po.user_id)
  order by po.id desc limit least(greatest(coalesce(p_limit, 30), 1), 60);
$$;

grant execute on function public.feed(bigint, int, boolean) to authenticated;

create or replace function public.post_comments_of(p_post bigint)
returns table (id bigint, user_id uuid, username text, body text, created_at timestamptz)
language sql stable security definer set search_path = public as $$
  select c.id, c.user_id, p.username, c.body, c.created_at from public.post_comments c join public.profiles p on p.id = c.user_id
  where c.post_id = p_post and public.can_social() order by c.id limit 100;
$$;

grant execute on function public.post_comments_of(bigint) to authenticated;
