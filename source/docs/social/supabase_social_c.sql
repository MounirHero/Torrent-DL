-- PS Play Social "C" (Lobby): rooms with roles, files with quotas and a cooldown, replies, reactions, presence with activity.
-- Needs the earlier scripts (schema, update_social_b, b47, b50 parts 1-4). Supabase: SQL Editor > New query > paste > Run.
-- Safe to run again: every change checks what is already there.
--
-- Free plan (checked Sept 2026): 500 MB database, 1 GB files, 5 GB of downloads a month. Every limit below is enforced HERE,
-- on the server, so a modified app cannot get around it. Errors come back as short codes ("cooldown:102") that PS Play
-- turns into a sentence.
-- Since March 2026 Supabase refuses DELETE on storage.objects from SQL (and such deletes never freed the real file anyway):
-- files are removed only through the Storage API. Expired files go to share_trash and PS Play deletes them (the owner's
-- console, or a moderator's).

-- ============================================================ 0) limits (one row, edit them here)
alter table public.app_limits add column if not exists share_cooldown_s int not null default 120;            -- one file every 2 minutes
alter table public.app_limits add column if not exists share_day_files int not null default 10;              -- files a day, per user
alter table public.app_limits add column if not exists share_day_bytes bigint not null default 20 * 1024 * 1024;
alter table public.app_limits add column if not exists share_user_bytes bigint not null default 30 * 1024 * 1024;   -- a user's live files
alter table public.app_limits add column if not exists share_room_bytes bigint not null default 50 * 1024 * 1024;   -- a room's files
alter table public.app_limits add column if not exists share_room_pins int not null default 5;
alter table public.app_limits add column if not exists share_global_bytes bigint not null default 800 * 1024 * 1024; -- of the free 1 GB
alter table public.app_limits add column if not exists share_ttl_days int not null default 30;
alter table public.app_limits add column if not exists dl_day_files int not null default 50;                 -- downloads a day, per user
-- the private cloud: 10 MB per user filled the free 1 GB with ~100 users; 3 MB keeps settings, themes and cheats
update public.app_limits set user_quota = 3 * 1024 * 1024 where id = 1 and user_quota > 3 * 1024 * 1024;

-- ============================================================ 1) presence, status, privacy
alter table public.profiles add column if not exists activity text check (char_length(activity) <= 60);
alter table public.profiles add column if not exists status_text text check (char_length(status_text) <= 80);
alter table public.profiles add column if not exists show_activity boolean not null default true;
alter table public.profiles add column if not exists friend_req_from text not null default 'all';
do $$ begin
  if not exists (select 1 from pg_constraint where conname = 'profiles_friend_req_from_check') then
    alter table public.profiles add constraint profiles_friend_req_from_check check (friend_req_from in ('all', 'rooms', 'nobody'));
  end if;
end $$;

-- what PS Play is doing ("watching Stremio", "in Homebrew Lab"), sent with the presence ping; hidden if show_activity is off
create or replace function public.touch_presence(p_activity text) returns void
language sql security definer set search_path = public as $$
  update public.profiles set last_seen = now(),
         activity = case when show_activity then left(nullif(trim(coalesce(p_activity, '')), ''), 60) else null end
   where id = auth.uid();
$$;
grant execute on function public.touch_presence(text) to authenticated;

create or replace function public.set_social_prefs(p_status text default null, p_show_activity boolean default null, p_friend_req text default null)
returns void language plpgsql security definer set search_path = public as $$
begin
  if auth.uid() is null then raise exception 'not signed in'; end if;
  if p_friend_req is not null and p_friend_req not in ('all', 'rooms', 'nobody') then raise exception 'bad value'; end if;
  update public.profiles set
    status_text = case when p_status is null then status_text else left(nullif(trim(p_status), ''), 80) end,
    show_activity = coalesce(p_show_activity, show_activity),
    activity = case when p_show_activity = false then null else activity end,
    friend_req_from = coalesce(p_friend_req, friend_req_from)
  where id = auth.uid();
end $$;
grant execute on function public.set_social_prefs(text, boolean, text) to authenticated;

create or replace function public.my_prefs()
returns table (status_text text, show_activity boolean, friend_req_from text, bio text, avatar_v bigint, created_at timestamptz, role text)
language sql stable security definer set search_path = public as $$
  select p.status_text, p.show_activity, p.friend_req_from, p.bio, p.avatar_v, p.created_at, p.role from public.profiles p where p.id = auth.uid();
$$;
grant execute on function public.my_prefs() to authenticated;

-- the Lobby: friends, online first, with what they are doing
create or replace function public.lobby_friends()
returns table (user_id uuid, username text, avatar_v bigint, online boolean, activity text, status_text text, last_seen timestamptz)
language sql stable security definer set search_path = public as $$
  select p.id, p.username, p.avatar_v, coalesce(p.last_seen > now() - interval '2 minutes', false),
         case when p.show_activity and p.last_seen > now() - interval '2 minutes' then p.activity end, p.status_text, p.last_seen
  from public.friendships f
  join public.profiles p on p.id = case when f.a = auth.uid() then f.b else f.a end
  where auth.uid() in (f.a, f.b) and f.accepted
  order by coalesce(p.last_seen > now() - interval '2 minutes', false) desc, p.last_seen desc nulls last, p.username
  limit 60;
$$;
grant execute on function public.lobby_friends() to authenticated;

-- someone's card: their numbers (the Profile page, and a friend's profile)
create or replace function public.profile_card(p_user uuid default null)
returns table (user_id uuid, username text, avatar_v bigint, bio text, status_text text, online boolean, activity text, joined timestamptz,
               friends int, rooms int, founded int, messages int, shares int, is_friend boolean)
language sql stable security definer set search_path = public as $$
  with u as (select coalesce(p_user, auth.uid()) id)
  select p.id, p.username, p.avatar_v, p.bio, p.status_text, coalesce(p.last_seen > now() - interval '2 minutes', false),
         case when p.show_activity and p.last_seen > now() - interval '2 minutes' then p.activity end, p.created_at,
         (select count(*) from public.friendships f where u.id in (f.a, f.b) and f.accepted)::int,
         (select count(*) from public.group_members m join public.groups g on g.id = m.group_id where m.user_id = u.id and not g.is_dm)::int,
         (select count(*) from public.groups g where g.owner = u.id and not g.is_dm)::int,
         (select count(*) from public.messages m where m.user_id = u.id and not m.deleted)::int,
         (select count(*) from public.shares s where s.owner = u.id)::int,
         exists (select 1 from public.friendships f where f.a = least(auth.uid(), u.id) and f.b = greatest(auth.uid(), u.id) and f.accepted)
  from u join public.profiles p on p.id = u.id
  where public.can_social() or u.id = auth.uid();
$$;
grant execute on function public.profile_card(uuid) to authenticated;

-- ============================================================ 2) rooms: category, rules, moderators, mute, bans, invites
alter table public.groups add column if not exists category text not null default 'other';
alter table public.groups add column if not exists share_policy text not null default 'members';
alter table public.groups add column if not exists slow_seconds int not null default 0;
alter table public.groups add column if not exists pinned_message bigint;
do $$ begin
  if not exists (select 1 from pg_constraint where conname = 'groups_category_check') then
    alter table public.groups add constraint groups_category_check check (category in ('help', 'retro', 'homebrew', 'film', 'music', 'other'));
  end if;
  if not exists (select 1 from pg_constraint where conname = 'groups_share_policy_check') then
    alter table public.groups add constraint groups_share_policy_check check (share_policy in ('members', 'members3d', 'admins'));
  end if;
  if not exists (select 1 from pg_constraint where conname = 'groups_slow_seconds_check') then
    alter table public.groups add constraint groups_slow_seconds_check check (slow_seconds between 0 and 300);
  end if;
end $$;
alter table public.group_members drop constraint if exists group_members_role_check;
alter table public.group_members add constraint group_members_role_check check (role in ('owner', 'admin', 'mod', 'member'));
alter table public.group_members add column if not exists muted_until timestamptz;

create table if not exists public.group_bans (
  group_id uuid not null references public.groups (id) on delete cascade,
  user_id uuid not null references public.profiles (id) on delete cascade,
  by_user uuid references public.profiles (id) on delete set null,
  created_at timestamptz not null default now(),
  primary key (group_id, user_id)
);
alter table public.group_bans enable row level security;
create table if not exists public.room_invites (
  group_id uuid not null references public.groups (id) on delete cascade,
  user_id uuid not null references public.profiles (id) on delete cascade,
  invited_by uuid not null references public.profiles (id) on delete cascade,
  created_at timestamptz not null default now(),
  primary key (group_id, user_id)
);
alter table public.room_invites enable row level security;
-- (no policies on these two: only the functions below read and write them)

create or replace function public.group_rank(g uuid, u uuid) returns int language sql stable security definer set search_path = public as $$
  select coalesce((select case role when 'owner' then 4 when 'admin' then 3 when 'mod' then 2 else 1 end
                     from public.group_members where group_id = g and user_id = u), 0);
$$;
create or replace function public.is_group_mod(g uuid) returns boolean language sql stable security definer set search_path = public as $$
  select public.group_rank(g, auth.uid()) >= 2;
$$;
grant execute on function public.group_rank(uuid, uuid), public.is_group_mod(uuid) to authenticated;

-- join: a public room by id, a private one by its code or by an invite; never while banned from it
create or replace function public.join_group(p_group uuid default null, p_code text default null) returns uuid
language plpgsql security definer set search_path = public as $$
declare g public.groups; c text;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  if p_code is not null then
    c := lower(regexp_replace(p_code, '[^A-Za-z0-9]', '', 'g'));
    select * into g from public.groups where lower(invite_code) = c and not is_dm;
  else
    select * into g from public.groups where id = p_group and not is_dm
       and (not is_private or exists (select 1 from public.room_invites i where i.group_id = p_group and i.user_id = auth.uid()));
  end if;
  if g.id is null then raise exception 'group not found'; end if;
  if exists (select 1 from public.blocks b where b.blocker = g.owner and b.blocked = auth.uid()) then raise exception 'group not found'; end if;
  if exists (select 1 from public.group_bans b where b.group_id = g.id and b.user_id = auth.uid()) then raise exception 'banned_room'; end if;
  insert into public.group_members (group_id, user_id) values (g.id, auth.uid()) on conflict do nothing;
  delete from public.room_invites where group_id = g.id and user_id = auth.uid();
  return g.id;
end $$;
grant execute on function public.join_group(uuid, text) to authenticated;

create or replace function public.room_invite(p_group uuid, p_user uuid) returns void
language plpgsql security definer set search_path = public as $$
declare g public.groups;
begin
  select * into g from public.groups where id = p_group and not is_dm;
  if g.id is null or not public.is_member(p_group) then raise exception 'not_member'; end if;
  if exists (select 1 from public.group_members where group_id = p_group and user_id = p_user) then return; end if;
  if exists (select 1 from public.group_bans where group_id = p_group and user_id = p_user) then raise exception 'banned_room'; end if;
  if (select count(*) from public.room_invites where invited_by = auth.uid() and created_at > now() - interval '1 day') >= 30 then
    raise exception 'too many invites today';
  end if;
  insert into public.room_invites (group_id, user_id, invited_by) values (p_group, p_user, auth.uid()) on conflict do nothing;
  perform public.notify(p_user, 'room_invite', auth.uid(), p_group, null, g.name);
end $$;
grant execute on function public.room_invite(uuid, uuid) to authenticated;

-- everything a moderator does to someone: admin / mod / member / mute / unmute / remove / ban / unban
create or replace function public.group_member_action(p_group uuid, p_user uuid, p_action text, p_minutes int default 60) returns void
language plpgsql security definer set search_path = public as $$
declare me int := public.group_rank(p_group, auth.uid()); them int := public.group_rank(p_group, p_user); gname text;
begin
  select name into gname from public.groups where id = p_group and not is_dm;
  if gname is null then raise exception 'group not found'; end if;
  if p_user = auth.uid() then raise exception 'not on yourself'; end if;
  if p_action = 'unban' then
    if me < 3 then raise exception 'only the group admins'; end if;
    delete from public.group_bans where group_id = p_group and user_id = p_user;
    return;
  end if;
  if them = 0 then raise exception 'not a member'; end if;
  if me <= them then raise exception 'not allowed'; end if;          -- only on someone of a lower rank
  if p_action = 'admin' then
    if me < 4 then raise exception 'only the owner names admins'; end if;
    update public.group_members set role = 'admin' where group_id = p_group and user_id = p_user;
  elsif p_action = 'mod' then
    if me < 3 then raise exception 'only the group admins'; end if;
    update public.group_members set role = 'mod' where group_id = p_group and user_id = p_user;
  elsif p_action = 'member' then
    update public.group_members set role = 'member' where group_id = p_group and user_id = p_user;
  elsif p_action = 'mute' then
    if me < 2 then raise exception 'not allowed'; end if;
    update public.group_members set muted_until = now() + make_interval(mins => least(greatest(coalesce(p_minutes, 60), 1), 10080))
     where group_id = p_group and user_id = p_user;
  elsif p_action = 'unmute' then
    update public.group_members set muted_until = null where group_id = p_group and user_id = p_user;
  elsif p_action = 'remove' then
    delete from public.group_members where group_id = p_group and user_id = p_user;
  elsif p_action = 'ban' then
    if me < 3 then raise exception 'only the group admins'; end if;
    delete from public.group_members where group_id = p_group and user_id = p_user;
    insert into public.group_bans (group_id, user_id, by_user) values (p_group, p_user, auth.uid()) on conflict do nothing;
  else raise exception 'unknown action'; end if;
  perform public.notify(p_user, 'room_' || p_action, auth.uid(), p_group, null, gname);
end $$;
grant execute on function public.group_member_action(uuid, uuid, text, int) to authenticated;

-- a room's settings (admins); null leaves a value as it is
create or replace function public.group_settings(p_group uuid, p_name text default null, p_desc text default null, p_private boolean default null,
                                                 p_category text default null, p_share_policy text default null, p_slow int default null)
returns void language plpgsql security definer set search_path = public as $$
begin
  if not public.is_group_admin(p_group) then raise exception 'only the group admins'; end if;
  if p_name is not null and char_length(trim(p_name)) not between 3 and 40 then raise exception 'the name needs 3 to 40 characters'; end if;
  update public.groups set
    name = coalesce(nullif(trim(coalesce(p_name, '')), ''), name),
    description = case when p_desc is null then description else nullif(left(trim(p_desc), 300), '') end,
    is_private = coalesce(p_private, is_private),
    category = coalesce(p_category, category),
    share_policy = coalesce(p_share_policy, share_policy),
    slow_seconds = coalesce(least(greatest(p_slow, 0), 300), slow_seconds)
  where id = p_group and not is_dm;
end $$;
grant execute on function public.group_settings(uuid, text, text, boolean, text, text, int) to authenticated;

-- my rooms (not the private chats), with members and who is online now (their first three names)
create or replace function public.my_rooms()
returns table (id uuid, name text, description text, is_private boolean, category text, role text, members int, online int, faces text, owner uuid)
language sql stable security definer set search_path = public as $$
  select g.id, g.name, g.description, g.is_private, g.category, m.role,
         (select count(*) from public.group_members x where x.group_id = g.id)::int,
         (select count(*) from public.group_members x join public.profiles p on p.id = x.user_id
           where x.group_id = g.id and p.last_seen > now() - interval '2 minutes')::int,
         (select string_agg(q.username, ',') from (select p.username from public.group_members x join public.profiles p on p.id = x.user_id
           where x.group_id = g.id and p.last_seen > now() - interval '2 minutes' order by p.last_seen desc limit 3) q),
         g.owner
  from public.group_members m join public.groups g on g.id = m.group_id
  where m.user_id = auth.uid() and not g.is_dm
  order by g.name;
$$;
grant execute on function public.my_rooms() to authenticated;

create or replace function public.rooms_discover(p_category text default null, p_query text default null)
returns table (id uuid, name text, description text, category text, members int, online int, is_member boolean)
language sql stable security definer set search_path = public as $$
  select g.id, g.name, g.description, g.category,
         (select count(*) from public.group_members x where x.group_id = g.id)::int as members,
         (select count(*) from public.group_members x join public.profiles p on p.id = x.user_id
           where x.group_id = g.id and p.last_seen > now() - interval '2 minutes')::int as online,
         public.is_member(g.id)
  from public.groups g
  where not g.is_private and not g.is_dm and public.can_social()
    and (p_category is null or p_category = '' or g.category = p_category)
    and (p_query is null or p_query = '' or g.name ilike '%' || p_query || '%' or coalesce(g.description, '') ilike '%' || p_query || '%')
    and not exists (select 1 from public.group_bans b where b.group_id = g.id and b.user_id = auth.uid())
  order by online desc, members desc, g.name
  limit 60;
$$;
grant execute on function public.rooms_discover(text, text) to authenticated;

-- the room's members, with their role, activity and mute
create or replace function public.room_members(p_group uuid)
returns table (user_id uuid, username text, avatar_v bigint, role text, online boolean, activity text, muted_until timestamptz)
language sql stable security definer set search_path = public as $$
  select p.id, p.username, p.avatar_v, m.role, coalesce(p.last_seen > now() - interval '2 minutes', false),
         case when p.show_activity and p.last_seen > now() - interval '2 minutes' then p.activity end,
         case when m.muted_until > now() then m.muted_until end
  from public.group_members m join public.profiles p on p.id = m.user_id join public.groups g on g.id = m.group_id
  where m.group_id = p_group and (not g.is_private or public.is_member(p_group) or public.is_mod())
  order by case m.role when 'owner' then 0 when 'admin' then 1 when 'mod' then 2 else 3 end,
           coalesce(p.last_seen > now() - interval '2 minutes', false) desc, p.username
  limit 200;
$$;
grant execute on function public.room_members(uuid) to authenticated;

-- ============================================================ 3) files: kinds, pins, expiry, check of the real size, trash
alter table public.shares drop constraint if exists shares_kind_check;
alter table public.shares add constraint shares_kind_check check (kind in ('save', 'cheats', 'theme', 'settings', 'screenshot'));
alter table public.shares add column if not exists sha256 text;
alter table public.shares add column if not exists file_name text check (char_length(file_name) <= 120);
alter table public.shares add column if not exists pinned boolean not null default false;
alter table public.shares add column if not exists expires_at timestamptz;
alter table public.shares add column if not exists verified boolean not null default false;
-- shares made before this update: visible, and they expire like the new ones
update public.shares set verified = true where not verified and created_at < now() - interval '1 hour';
update public.shares set expires_at = created_at + interval '30 days' where expires_at is null and not pinned;
create index if not exists shares_room on public.shares (group_id, created_at desc);
create index if not exists shares_owner on public.shares (owner, created_at desc);

create table if not exists public.share_trash (
  path text primary key,                 -- '<share id>/' : everything under it goes
  bucket text not null default 'shared',
  owner uuid,
  size bigint not null default 0,
  created_at timestamptz not null default now()
);
alter table public.share_trash enable row level security;
create table if not exists public.share_downloads (
  user_id uuid not null references public.profiles (id) on delete cascade,
  share_id uuid not null,
  at timestamptz not null default now(),
  primary key (user_id, share_id)
);
alter table public.share_downloads enable row level security;

-- a share removed (expired, deleted, its room gone): its file waits in the trash for PS Play to delete it
create or replace function public.share_to_trash() returns trigger language plpgsql security definer set search_path = public as $$
begin
  insert into public.share_trash (path, owner, size) values (old.id::text || '/', old.owner, old.size) on conflict do nothing;
  return old;
end $$;
drop trigger if exists shares_trash on public.shares;
create trigger shares_trash after delete on public.shares for each row execute function public.share_to_trash();

-- what is in use now, in bytes: live shares, the trash not deleted yet, the private cloud
create or replace function public.files_used() returns bigint language sql stable security definer set search_path = public as $$
  select coalesce((select sum(size) from public.shares), 0) + coalesce((select sum(size) from public.share_trash), 0)
       + coalesce((select sum(size) from public.user_files), 0);
$$;

-- every rule of a new share, checked by the server (the app shows the same numbers from share_allowance)
create or replace function public.share_rules() returns trigger language plpgsql security definer set search_path = public as $$
declare
  lim public.app_limits; g public.groups; mem public.group_members;
  last timestamptz; nf int; nb bigint; used bigint; r record;
begin
  select * into lim from public.app_limits where id = 1;
  new.owner := auth.uid();
  if new.owner is null or not public.can_social() then raise exception 'social'; end if;
  if new.group_id is not null then
    select * into g from public.groups where id = new.group_id;
    select * into mem from public.group_members where group_id = new.group_id and user_id = new.owner;
    if mem.user_id is null then raise exception 'not_member'; end if;
    if mem.muted_until > now() then raise exception 'muted'; end if;
    if g.share_policy = 'admins' and public.group_rank(g.id, new.owner) < 3 then raise exception 'policy_admins'; end if;
    if g.share_policy = 'members3d' and mem.joined_at > now() - interval '3 days' and public.group_rank(g.id, new.owner) < 2 then
      raise exception 'policy_new';
    end if;
  end if;
  if new.size <= 0 or new.size > lim.max_file then raise exception 'too_big:%', lim.max_file; end if;
  select max(created_at) into last from public.shares where owner = new.owner;
  if last is not null and last > now() - make_interval(secs => lim.share_cooldown_s) then
    raise exception 'cooldown:%', greatest(1, ceil(extract(epoch from (last + make_interval(secs => lim.share_cooldown_s) - now())))::int);
  end if;
  select count(*), coalesce(sum(size), 0) into nf, nb from public.shares where owner = new.owner and created_at > now() - interval '24 hours';
  if nf >= lim.share_day_files then raise exception 'day_files:%', lim.share_day_files; end if;
  if nb + new.size > lim.share_day_bytes then raise exception 'day_bytes:%', lim.share_day_bytes; end if;
  select coalesce(sum(size), 0) into used from public.shares where owner = new.owner and (expires_at is null or expires_at > now());
  if used + new.size > lim.share_user_bytes then raise exception 'user_full:%', lim.share_user_bytes; end if;
  -- the room is full: its oldest files nobody pinned (older than a day) make room, else no
  select coalesce(sum(size), 0) into used from public.shares where group_id is not distinct from new.group_id;
  if used + new.size > lim.share_room_bytes then
    for r in select id, size from public.shares where group_id is not distinct from new.group_id and not pinned
              and created_at < now() - interval '1 day' order by created_at loop
      exit when used + new.size <= lim.share_room_bytes;
      delete from public.shares where id = r.id;
      used := used - r.size;
    end loop;
    if used + new.size > lim.share_room_bytes then raise exception 'room_full:%', lim.share_room_bytes; end if;
  end if;
  if public.files_used() + new.size > lim.share_global_bytes then raise exception 'global_full'; end if;
  new.verified := false;
  new.pinned := false;
  new.downloads := 0;
  new.expires_at := now() + make_interval(days => lim.share_ttl_days);
  new.created_at := now();
  return new;
end $$;
drop trigger if exists shares_rules on public.shares;
create trigger shares_rules before insert on public.shares for each row execute function public.share_rules();

-- a share is made through here: the same file (SHA-256) already in the room is reused, nothing is uploaded again
create or replace function public.share_create(p_kind text, p_title text, p_desc text, p_title_id text, p_group uuid, p_size bigint,
                                               p_sha256 text, p_file_name text)
returns table (id uuid, existing boolean) language plpgsql security definer set search_path = public as $$
declare sid uuid;
begin
  if p_sha256 is not null then
    select s.id into sid from public.shares s where s.group_id is not distinct from p_group and s.sha256 = lower(p_sha256) and s.verified
      and (s.group_id is null or public.is_member(s.group_id)) limit 1;
    if sid is not null then return query select sid, true; return; end if;
  end if;
  insert into public.shares (kind, title, description, title_id, group_id, size, sha256, file_name)
    values (p_kind, left(trim(p_title), 80), nullif(left(trim(coalesce(p_desc, '')), 500), ''), nullif(p_title_id, ''), p_group, p_size,
            lower(p_sha256), left(p_file_name, 120))
    returning shares.id into sid;
  return query select sid, false;
end $$;
grant execute on function public.share_create(text, text, text, text, uuid, bigint, text, text) to authenticated;

-- after the upload: the file must be there, '<id>/file', exactly as big as declared; else the share goes
create or replace function public.share_confirm(p_share uuid) returns boolean
language plpgsql security definer set search_path = public as $$
declare s public.shares; real bigint;
begin
  select * into s from public.shares where id = p_share and owner = auth.uid();
  if s.id is null then raise exception 'not found'; end if;
  if s.verified then return true; end if;
  select (o.metadata ->> 'size')::bigint into real from storage.objects o where o.bucket_id = 'shared' and o.name = p_share::text || '/file';
  if real is null or real <> s.size or real > (select max_file from public.app_limits where id = 1) then
    delete from public.shares where id = p_share;
    return false;
  end if;
  update public.shares set verified = true where id = p_share;
  return true;
end $$;
grant execute on function public.share_confirm(uuid) to authenticated;

-- the numbers the Share sheet shows (the same rules as share_rules)
create or replace function public.share_allowance(p_group uuid default null)
returns table (wait_s int, day_files int, day_files_max int, day_bytes bigint, day_bytes_max bigint, user_bytes bigint, user_bytes_max bigint,
               room_bytes bigint, room_bytes_max bigint, pins int, pins_max int, global_bytes bigint, global_max bigint, max_file bigint,
               ttl_days int, can_share boolean, reason text)
language plpgsql stable security definer set search_path = public as $$
declare lim public.app_limits; last timestamptz; w int := 0; nf int; nb bigint; ub bigint; rb bigint; np int; gb bigint; ok boolean := true; why text := '';
        g public.groups; mem public.group_members;
begin
  select * into lim from public.app_limits where id = 1;
  select max(created_at) into last from public.shares where owner = auth.uid();
  if last is not null and last > now() - make_interval(secs => lim.share_cooldown_s) then
    w := greatest(1, ceil(extract(epoch from (last + make_interval(secs => lim.share_cooldown_s) - now())))::int);
  end if;
  select count(*), coalesce(sum(size), 0) into nf, nb from public.shares where owner = auth.uid() and created_at > now() - interval '24 hours';
  select coalesce(sum(size), 0) into ub from public.shares where owner = auth.uid() and (expires_at is null or expires_at > now());
  select coalesce(sum(size), 0), count(*) filter (where pinned) into rb, np from public.shares where group_id is not distinct from p_group;
  gb := public.files_used();
  if not public.can_social() then ok := false; why := 'social';
  elsif p_group is not null then
    select * into g from public.groups where id = p_group;
    select * into mem from public.group_members where group_id = p_group and user_id = auth.uid();
    if mem.user_id is null then ok := false; why := 'not_member';
    elsif mem.muted_until > now() then ok := false; why := 'muted';
    elsif g.share_policy = 'admins' and public.group_rank(p_group, auth.uid()) < 3 then ok := false; why := 'policy_admins';
    elsif g.share_policy = 'members3d' and mem.joined_at > now() - interval '3 days' and public.group_rank(p_group, auth.uid()) < 2 then
      ok := false; why := 'policy_new';
    end if;
  end if;
  if ok and nf >= lim.share_day_files then ok := false; why := 'day_files'; end if;
  if ok and gb >= lim.share_global_bytes then ok := false; why := 'global_full'; end if;
  return query select w, nf, lim.share_day_files, nb, lim.share_day_bytes, ub, lim.share_user_bytes, rb, lim.share_room_bytes, np,
                      lim.share_room_pins, gb, lim.share_global_bytes, lim.max_file, lim.share_ttl_days, ok, why;
end $$;
grant execute on function public.share_allowance(uuid) to authenticated;

-- a room's files (null = the public ones), pinned first
create or replace function public.room_files(p_group uuid default null, p_kind text default null)
returns table (id uuid, kind text, title text, description text, title_id text, size bigint, downloads int, created_at timestamptz,
               expires_at timestamptz, pinned boolean, owner uuid, owner_name text, mine boolean, file_name text)
language sql stable security definer set search_path = public as $$
  select s.id, s.kind, s.title, s.description, s.title_id, s.size, s.downloads, s.created_at, s.expires_at, s.pinned, s.owner, p.username,
         s.owner = auth.uid(), s.file_name
  from public.shares s join public.profiles p on p.id = s.owner
  where s.verified and s.group_id is not distinct from p_group and (s.expires_at is null or s.expires_at > now())
    and public.can_social() and (p_group is null or public.is_member(p_group) or public.is_mod())
    and (p_kind is null or p_kind = '' or s.kind = p_kind)
    and not exists (select 1 from public.blocks b where b.blocker = auth.uid() and b.blocked = s.owner)
  order by s.pinned desc, s.created_at desc
  limit 100;
$$;
grant execute on function public.room_files(uuid, text) to authenticated;

-- download: counted once per person; at most dl_day_files new downloads a day (the free plan's 5 GB a month)
create or replace function public.share_download(p_share uuid)
returns table (path text, size bigint, title text, kind text, title_id text, file_name text)
language plpgsql security definer set search_path = public as $$
declare s public.shares; n int;
begin
  select * into s from public.shares sh where sh.id = p_share and sh.verified and (sh.expires_at is null or sh.expires_at > now());
  if s.id is null or not public.can_social() or (s.group_id is not null and not public.is_member(s.group_id) and not public.is_mod()) then
    raise exception 'not found';
  end if;
  if not exists (select 1 from public.share_downloads d where d.user_id = auth.uid() and d.share_id = p_share) then
    select count(*) into n from public.share_downloads d where d.user_id = auth.uid() and d.at > now() - interval '24 hours';
    if n >= (select dl_day_files from public.app_limits where id = 1) then raise exception 'dl_day'; end if;
    insert into public.share_downloads (user_id, share_id) values (auth.uid(), p_share);
    update public.shares set downloads = downloads + 1 where id = p_share;
  end if;
  return query select p_share::text || '/file', s.size, s.title, s.kind, s.title_id, s.file_name;
end $$;
grant execute on function public.share_download(uuid) to authenticated;

create or replace function public.share_pin(p_share uuid, p_on boolean) returns void
language plpgsql security definer set search_path = public as $$
declare s public.shares; lim public.app_limits;
begin
  select * into lim from public.app_limits where id = 1;
  select * into s from public.shares where id = p_share;
  if s.id is null then raise exception 'not found'; end if;
  if not ((s.group_id is not null and public.is_group_mod(s.group_id)) or public.is_mod()) then raise exception 'not allowed'; end if;
  if p_on and not s.pinned and (select count(*) from public.shares where group_id is not distinct from s.group_id and pinned) >= lim.share_room_pins then
    raise exception 'pins_full:%', lim.share_room_pins;
  end if;
  update public.shares set pinned = p_on, expires_at = case when p_on then null else now() + make_interval(days => lim.share_ttl_days) end
   where id = p_share;
end $$;
grant execute on function public.share_pin(uuid, boolean) to authenticated;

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

create or replace function public.message_send(p_group uuid, p_body text, p_reply bigint default null, p_share uuid default null) returns bigint
language plpgsql security definer set search_path = public as $$
declare mid bigint;
begin
  if not public.can_social() or (p_group is not null and not public.is_member(p_group)) then raise exception 'not_member'; end if;
  insert into public.messages (group_id, user_id, body, reply_to, share_id)
    values (p_group, auth.uid(), left(trim(p_body), 500), p_reply, p_share) returning id into mid;
  return mid;
end $$;
grant execute on function public.message_send(uuid, text, bigint, uuid) to authenticated;

create or replace function public.message_delete(p_message bigint) returns void
language plpgsql security definer set search_path = public as $$
declare m public.messages;
begin
  select * into m from public.messages where id = p_message;
  if m.id is null then return; end if;
  if not (m.user_id = auth.uid() or public.is_mod() or (m.group_id is not null and public.is_group_mod(m.group_id))) then raise exception 'not allowed'; end if;
  update public.messages set deleted = true where id = p_message;
end $$;
grant execute on function public.message_delete(bigint) to authenticated;

create or replace function public.pin_message(p_group uuid, p_message bigint) returns void
language plpgsql security definer set search_path = public as $$
begin
  if not public.is_group_mod(p_group) then raise exception 'not allowed'; end if;
  if p_message is not null and not exists (select 1 from public.messages where id = p_message and group_id = p_group and not deleted) then
    raise exception 'not found';
  end if;
  update public.groups set pinned_message = p_message where id = p_group and not is_dm;
end $$;
grant execute on function public.pin_message(uuid, bigint) to authenticated;

-- a room's card: settings, the pinned message, the code (admins only), my role, the file space
create or replace function public.room_info(p_group uuid)
returns table (id uuid, name text, description text, is_private boolean, category text, share_policy text, slow_seconds int,
               pinned_message bigint, pinned_user text, pinned_body text, invite_code text, my_role text, my_muted_until timestamptz,
               members int, online int, files_bytes bigint, files int, pins int, owner_name text, created_at timestamptz)
language sql stable security definer set search_path = public as $$
  select g.id, g.name, g.description, g.is_private, g.category, g.share_policy, g.slow_seconds,
         pm.id, pp.username, left(pm.body, 200),
         case when public.is_group_admin(g.id) then g.invite_code end,
         m.role, case when m.muted_until > now() then m.muted_until end,
         (select count(*) from public.group_members x where x.group_id = g.id)::int,
         (select count(*) from public.group_members x join public.profiles p on p.id = x.user_id
           where x.group_id = g.id and p.last_seen > now() - interval '2 minutes')::int,
         (select coalesce(sum(size), 0) from public.shares s where s.group_id = g.id)::bigint,
         (select count(*) from public.shares s where s.group_id = g.id and s.verified)::int,
         (select count(*) from public.shares s where s.group_id = g.id and s.pinned)::int,
         op.username, g.created_at
  from public.groups g
  left join public.group_members m on m.group_id = g.id and m.user_id = auth.uid()
  left join public.messages pm on pm.id = g.pinned_message and not pm.deleted
  left join public.profiles pp on pp.id = pm.user_id
  left join public.profiles op on op.id = g.owner
  where g.id = p_group and not g.is_dm and (not g.is_private or public.is_member(g.id) or public.is_mod());
$$;
grant execute on function public.room_info(uuid) to authenticated;

-- ============================================================ 5) friends: who may ask, suggestions, the blocked list
create or replace function public.friend_request(p_user uuid) returns text
language plpgsql security definer set search_path = public as $$
declare
  me uuid := auth.uid();
  lo uuid;
  hi uuid;
  f public.friendships;
  pol text;
begin
  if me is null or p_user is null or p_user = me then raise exception 'not allowed'; end if;
  if not public.can_social() then raise exception 'social not allowed for this account'; end if;
  if exists (select 1 from public.blocks where (blocker = me and blocked = p_user) or (blocker = p_user and blocked = me)) then
    raise exception 'blocked';
  end if;
  lo := least(me, p_user);
  hi := greatest(me, p_user);
  select * into f from public.friendships where a = lo and b = hi;
  if found then
    if not f.accepted and f.requested_by <> me then
      update public.friendships set accepted = true where a = lo and b = hi;
      return 'friends';
    end if;
    return case when f.accepted then 'friends' else 'sent' end;
  end if;
  select friend_req_from into pol from public.profiles where id = p_user;
  if pol = 'nobody' then raise exception 'not_accepting'; end if;
  if pol = 'rooms' and not exists (select 1 from public.group_members m1 join public.group_members m2 on m2.group_id = m1.group_id
                                    join public.groups g on g.id = m1.group_id
                                    where m1.user_id = me and m2.user_id = p_user and not g.is_dm) then
    raise exception 'rooms_only';
  end if;
  if (select count(*) from public.friendships where requested_by = me and not accepted and created_at > now() - interval '1 day') >= 30 then
    raise exception 'too many requests today';
  end if;
  insert into public.friendships (a, b, requested_by) values (lo, hi, me);
  return 'sent';
end $$;
grant execute on function public.friend_request(uuid) to authenticated;

-- people in my rooms who are not friends yet (and nobody blocked either way)
create or replace function public.friend_suggestions()
returns table (user_id uuid, username text, avatar_v bigint, online boolean, shared int)
language sql stable security definer set search_path = public as $$
  select p.id, p.username, p.avatar_v, coalesce(p.last_seen > now() - interval '2 minutes', false), count(distinct m1.group_id)::int
  from public.group_members m1
  join public.groups g on g.id = m1.group_id and not g.is_dm
  join public.group_members m2 on m2.group_id = m1.group_id and m2.user_id <> auth.uid()
  join public.profiles p on p.id = m2.user_id
  where m1.user_id = auth.uid()
    and not exists (select 1 from public.friendships f where f.a = least(auth.uid(), p.id) and f.b = greatest(auth.uid(), p.id))
    and not exists (select 1 from public.blocks b where (b.blocker = auth.uid() and b.blocked = p.id) or (b.blocker = p.id and b.blocked = auth.uid()))
    and p.friend_req_from <> 'nobody'
  group by p.id, p.username, p.avatar_v, p.last_seen
  order by count(distinct m1.group_id) desc, coalesce(p.last_seen > now() - interval '2 minutes', false) desc, p.username
  limit 12;
$$;
grant execute on function public.friend_suggestions() to authenticated;

create or replace function public.my_blocks() returns table (user_id uuid, username text, created_at timestamptz)
language sql stable security definer set search_path = public as $$
  select b.blocked, p.username, b.created_at from public.blocks b join public.profiles p on p.id = b.blocked
  where b.blocker = auth.uid() order by b.created_at desc;
$$;
create or replace function public.unblock(p_user uuid) returns void
language sql security definer set search_path = public as $$
  delete from public.blocks where blocker = auth.uid() and blocked = p_user;
$$;
grant execute on function public.my_blocks(), public.unblock(uuid) to authenticated;

-- ============================================================ 6) posts and comments: anti-spam
create or replace function public.post_rate() returns trigger language plpgsql security definer set search_path = public as $$
begin
  if exists (select 1 from public.posts where user_id = new.user_id and created_at > now() - interval '60 seconds') then raise exception 'post_slow'; end if;
  if (select count(*) from public.posts where user_id = new.user_id and created_at > now() - interval '24 hours') >= 20 then raise exception 'post_day'; end if;
  return new;
end $$;
drop trigger if exists posts_rate on public.posts;
create trigger posts_rate before insert on public.posts for each row execute function public.post_rate();
create or replace function public.comment_rate() returns trigger language plpgsql security definer set search_path = public as $$
begin
  if (select count(*) from public.post_comments where user_id = new.user_id and created_at > now() - interval '30 seconds') >= 5 then
    raise exception 'slow down';
  end if;
  return new;
end $$;
drop trigger if exists comments_rate on public.post_comments;
create trigger comments_rate before insert on public.post_comments for each row execute function public.comment_rate();

-- ============================================================ 7) account removal that works again
-- PS Play deletes the files first (my_storage_objects + the Storage API), then calls this: the rows go with the profile
create or replace function public.my_storage_objects() returns table (bucket text, path text)
language sql stable security definer set search_path = public as $$
  select o.bucket_id, o.name from storage.objects o
  where (o.bucket_id = 'userdata' and (storage.foldername(o.name))[1] = auth.uid()::text)
     or (o.bucket_id = 'shared' and exists (select 1 from public.shares s where s.id::text = (storage.foldername(o.name))[1] and s.owner = auth.uid()))
     or (o.bucket_id = 'avatars' and o.name = auth.uid()::text || '.jpg')
  limit 500;
$$;
grant execute on function public.my_storage_objects() to authenticated;
create or replace function public.delete_my_account() returns void language plpgsql security definer set search_path = public as $$
declare uid uuid := auth.uid();
begin
  if uid is null then raise exception 'not signed in'; end if;
  delete from public.groups where owner = uid;         -- their rooms, with the rooms' files (to the trash)
  delete from auth.users where id = uid;               -- the profile and everything of theirs follows (on delete cascade)
end $$;
grant execute on function public.delete_my_account() to authenticated;

-- ============================================================ 8) cleaning (pg_cron if it is on; else PS Play calls social_housekeep)
create or replace function public.social_cleanup() returns text language plpgsql security definer set search_path = public as $$
declare n1 int := 0; n2 int := 0; n3 int := 0; n4 int := 0; lim public.app_limits;
begin
  select * into lim from public.app_limits where id = 1;
  -- files: expired ones go to the trash; the owners hear 3 days before
  insert into public.notifications (user_id, kind, actor, group_id, body)
    select s.owner, 'share_expiring', null, s.group_id, s.title from public.shares s
     where not s.pinned and s.expires_at between now() + interval '2 days' and now() + interval '3 days'
       and not exists (select 1 from public.notifications n where n.user_id = s.owner and n.kind = 'share_expiring' and n.body = s.title
                       and n.created_at > now() - interval '2 days');
  delete from public.shares where not pinned and expires_at < now();
  get diagnostics n1 = row_count;
  delete from public.shares where not verified and created_at < now() - interval '30 minutes';   -- uploads never confirmed
  delete from public.share_downloads where at < now() - interval '30 days';
  -- chat: 30 days, and at most 3000 messages a room
  delete from public.messages where created_at < now() - interval '30 days';
  get diagnostics n2 = row_count;
  delete from public.messages m using (
    select id from (select id, row_number() over (partition by group_id order by id desc) rn from public.messages) x where x.rn > 3000
  ) old where m.id = old.id;
  delete from public.notifications where created_at < now() - interval '30 days' or (read and created_at < now() - interval '10 days');
  get diagnostics n3 = row_count;
  delete from public.posts where (deleted and created_at < now() - interval '7 days') or created_at < now() - interval '365 days';
  delete from public.room_invites where created_at < now() - interval '14 days';
  delete from public.reports where status <> 'open' and created_at < now() - interval '60 days';
  get diagnostics n4 = row_count;
  return format('files %s, messages %s, notifications %s, reports %s', n1, n2, n3, n4);
end $$;
revoke execute on function public.social_cleanup() from public, anon, authenticated;

create or replace function public.social_housekeep() returns text
language plpgsql security definer set search_path = public as $$
declare last timestamptz;
begin
  select t into last from public.social_meta where k = 'housekeep';
  if last is not null and last > now() - interval '6 hours' then return 'not yet'; end if;
  insert into public.social_meta (k, t) values ('housekeep', now()) on conflict (k) do update set t = now();
  return public.social_cleanup();
end $$;
grant execute on function public.social_housekeep() to authenticated;

do $$ begin
  if exists (select 1 from pg_namespace where nspname = 'cron') then
    begin perform cron.unschedule('psplay-clean-shares'); exception when others then null; end;     -- it deleted storage rows: refused now
    begin perform cron.unschedule('psplay-clean-messages'); exception when others then null; end;
    begin perform cron.unschedule('psplay-social-cleanup'); exception when others then null; end;
    perform cron.schedule('psplay-social-cleanup', '20 * * * *', 'select public.social_cleanup()');
  end if;
exception when others then
  raise notice 'pg_cron not available: PS Play runs the cleaning (social_housekeep)';
end $$;

-- ============================================================ 9) grants for the new tables (RLS above decides row by row)
grant select on public.app_limits to authenticated;
revoke all on public.group_bans, public.room_invites, public.share_trash, public.share_downloads, public.message_reactions from anon;
