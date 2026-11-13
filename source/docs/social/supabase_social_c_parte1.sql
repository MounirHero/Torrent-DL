-- PS Play Social C - PARTE 1 di 7. Esegui le parti IN ORDINE (1, 2, 3...): SQL Editor > New query > incolla > Run.
-- Ogni parte si puo' rieseguire. Alla fine di ogni parte compare una riga 'parte 1 ok'.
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
select 'parte 1 di 7 ok' as risultato;
