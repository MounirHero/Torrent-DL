-- PS Play Social - update b50: fixes + the new social features (text-first, light on space).
-- Supabase > SQL Editor > + (new empty query) > paste ALL of this file > Run. Safe to run again.
-- Needs supabase_schema.sql + supabase_update_social_b.sql + supabase_update_social_b47.sql first.
--
-- FIXES
--  * creating a PRIVATE group failed: the app inserted the row and asked it back, but the row-level security reads it
--    before the owner is a member -> "new row violates row-level security". Now group_create() does it server side.
--  * invite codes: case, spaces and dashes no longer matter.
--  * old accounts without the rules accepted (terms_at null) could not use any social feature: social_status() tells
--    the app why, accept_rules() fixes it from the app.
--  * friend requests: a notification for the person who receives it (and for the sender when it is accepted).
-- NEW
--  * notifications (friend requests, accepted, someone joined your group, mentions @name, replies, likes)
--  * a text board: posts (500 characters), likes, comments; from you, your friends and public posts
--  * unread counts per chat, read marks
--  * group admin: description, promote / remove members, new invite code
--  * housekeeping so the free 500 MB database does not fill: old messages, notifications and posts are trimmed

-- ============================================================ status and rules
create or replace function public.social_status()
returns table (signed_in boolean, has_profile boolean, age_ok boolean, rules_ok boolean, banned boolean, can_social boolean)
language sql stable security definer set search_path = public as $$
  select auth.uid() is not null, p.id is not null, coalesce(p.age_ok, false), p.terms_at is not null,
         coalesce(p.banned_until > now(), false), public.can_social()
  from (select 1) x left join public.profiles p on p.id = auth.uid();
$$;
grant execute on function public.social_status() to authenticated;

create or replace function public.accept_rules(p_age_ok boolean) returns void
language plpgsql security definer set search_path = public as $$
begin
  if auth.uid() is null then raise exception 'not signed in'; end if;
  update public.profiles set terms_at = coalesce(terms_at, now()), age_ok = age_ok or coalesce(p_age_ok, false) where id = auth.uid();
end $$;
grant execute on function public.accept_rules(boolean) to authenticated;

-- ============================================================ groups
create or replace function public.group_create(p_name text, p_private boolean, p_desc text default null)
returns table (id uuid, invite_code text)
language plpgsql security definer set search_path = public as $$
declare g public.groups;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  if char_length(trim(p_name)) not between 3 and 40 then raise exception 'the name needs 3 to 40 characters'; end if;
  if (select count(*) from public.groups gr where gr.owner = auth.uid() and not gr.is_dm) >= 20 then raise exception 'you already own 20 groups'; end if;
  insert into public.groups (name, description, is_private, owner)
    values (trim(p_name), nullif(trim(coalesce(p_desc, '')), ''), coalesce(p_private, true), auth.uid()) returning * into g;
  -- the trigger groups_owner made me its owner
  return query select g.id, g.invite_code;
end $$;
grant execute on function public.group_create(text, boolean, text) to authenticated;

create or replace function public.join_group(p_group uuid default null, p_code text default null) returns uuid
language plpgsql security definer set search_path = public as $$
declare g public.groups; c text;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  if p_code is not null then
    c := lower(regexp_replace(p_code, '[^A-Za-z0-9]', '', 'g'));
    select * into g from public.groups where lower(invite_code) = c and not is_dm;
  else
    select * into g from public.groups where id = p_group and not is_private and not is_dm;
  end if;
  if g.id is null then raise exception 'group not found'; end if;
  if exists (select 1 from public.blocks b where b.blocker = g.owner and b.blocked = auth.uid()) then raise exception 'group not found'; end if;
  insert into public.group_members (group_id, user_id) values (g.id, auth.uid()) on conflict do nothing;
  return g.id;
end $$;
grant execute on function public.join_group(uuid, text) to authenticated;

create or replace function public.group_set_info(p_group uuid, p_name text, p_desc text) returns void
language plpgsql security definer set search_path = public as $$
begin
  if not public.is_group_admin(p_group) then raise exception 'only the group admins'; end if;
  update public.groups set name = coalesce(nullif(trim(p_name), ''), name), description = nullif(trim(coalesce(p_desc, '')), '') where id = p_group and not is_dm;
end $$;
grant execute on function public.group_set_info(uuid, text, text) to authenticated;

create or replace function public.group_new_code(p_group uuid) returns text
language plpgsql security definer set search_path = public as $$
declare c text := substr(replace(gen_random_uuid()::text, '-', ''), 1, 12);
begin
  if not public.is_group_admin(p_group) then raise exception 'only the group admins'; end if;
  update public.groups set invite_code = c where id = p_group and not is_dm;
  return c;
end $$;
grant execute on function public.group_new_code(uuid) to authenticated;

-- p_role: 'admin', 'member' or 'remove'
create or replace function public.group_set_role(p_group uuid, p_user uuid, p_role text) returns void
language plpgsql security definer set search_path = public as $$
declare own uuid;
begin
  select owner into own from public.groups where id = p_group and not is_dm;
  if own is null then raise exception 'group not found'; end if;
  if p_user = own then raise exception 'the owner stays'; end if;
  if p_role = 'admin' or p_role = 'member' then
    if own <> auth.uid() then raise exception 'only the owner names admins'; end if;
    update public.group_members set role = p_role where group_id = p_group and user_id = p_user;
  elsif p_role = 'remove' then
    if not public.is_group_admin(p_group) then raise exception 'only the group admins'; end if;
    delete from public.group_members where group_id = p_group and user_id = p_user;
  else raise exception 'unknown role'; end if;
end $$;
grant execute on function public.group_set_role(uuid, uuid, text) to authenticated;

-- ============================================================ friends by name
create or replace function public.friend_request_name(p_name text) returns text
language plpgsql security definer set search_path = public as $$
declare u uuid;
begin
  select id into u from public.profiles where lower(username) = lower(trim(p_name));
  if u is null then raise exception 'user not found'; end if;
  return public.friend_request(u);
end $$;
grant execute on function public.friend_request_name(text) to authenticated;

-- ============================================================ notifications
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

-- @mentions in chat messages: the people named, if they can read that room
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

-- ============================================================ read marks and unread counts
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

-- unread messages in each of my rooms (capped at 99), plus notifications and friend requests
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

-- ============================================================ the board: text posts, likes, comments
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

-- the board: my posts, my friends' posts, and everyone's public posts; newest first; p_before for older pages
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

-- ============================================================ housekeeping (the free plan has 500 MB)
create table if not exists public.social_meta (k text primary key, t timestamptz);
create or replace function public.social_housekeep() returns text
language plpgsql security definer set search_path = public as $$
declare last timestamptz; n1 int := 0; n2 int := 0; n3 int := 0;
begin
  select t into last from public.social_meta where k = 'housekeep';
  if last is not null and last > now() - interval '12 hours' then return 'not yet'; end if;
  insert into public.social_meta (k, t) values ('housekeep', now()) on conflict (k) do update set t = now();
  -- chat: older than 180 days, and every room keeps at most its last 3000 messages
  delete from public.messages where created_at < now() - interval '180 days';
  get diagnostics n1 = row_count;
  delete from public.messages m using (
    select id from (select id, row_number() over (partition by group_id order by id desc) rn from public.messages) x where x.rn > 3000
  ) old where m.id = old.id;
  delete from public.notifications where created_at < now() - interval '45 days' or (read and created_at < now() - interval '10 days');
  get diagnostics n2 = row_count;
  delete from public.posts where (deleted and created_at < now() - interval '7 days') or created_at < now() - interval '365 days';
  get diagnostics n3 = row_count;
  return format('messages %s, notifications %s, posts %s', n1, n2, n3);
end $$;
grant execute on function public.social_housekeep() to authenticated;
