-- PS Play Social - Supabase schema (v1)
-- Run in Supabase: Dashboard > SQL Editor > New query > paste everything > Run. Safe to run again (updates in place).
-- Everything is protected by Row Level Security: the public "anon" key in the app can only do what these policies allow.

-- ============================================================ settings
-- per-user cloud space, in bytes, and the biggest single file
create table if not exists public.app_limits (
  id int primary key default 1 check (id = 1),
  user_quota bigint not null default 10 * 1024 * 1024,      -- 10 MB per account: the free plan has 1 GB of files in total
  max_file bigint not null default 4 * 1024 * 1024,         -- 4 MB per file (PS Play compresses before uploading)
  min_age_social int not null default 16                    -- chat, groups and sharing
);
insert into public.app_limits (id) values (1) on conflict do nothing;

-- ============================================================ profiles
create table if not exists public.profiles (
  id uuid primary key references auth.users (id) on delete cascade,
  username text not null unique check (username ~ '^[A-Za-z0-9_]{3,20}$'),
  avatar text,
  age_ok boolean not null default false,                   -- declared at least app_limits.min_age_social
  terms_at timestamptz,                                    -- community rules accepted
  role text not null default 'user' check (role in ('user', 'mod', 'admin')),
  banned_until timestamptz,
  created_at timestamptz not null default now()
);
alter table public.profiles enable row level security;
drop policy if exists "profiles readable by signed-in users" on public.profiles;
create policy "profiles readable by signed-in users" on public.profiles for select to authenticated using (true);
drop policy if exists "own profile editable" on public.profiles;
create policy "own profile editable" on public.profiles for update to authenticated
  using (id = auth.uid()) with check (id = auth.uid() and role = (select role from public.profiles p where p.id = auth.uid())
                                      and banned_until is not distinct from (select banned_until from public.profiles p where p.id = auth.uid()));

-- the profile is created from the sign-up metadata (username, age_ok, terms) sent by PS Play
create or replace function public.handle_new_user() returns trigger language plpgsql security definer set search_path = public as $$
begin
  insert into public.profiles (id, username, age_ok, terms_at)
  values (new.id, new.raw_user_meta_data ->> 'username', coalesce((new.raw_user_meta_data ->> 'age_ok')::boolean, false),
          case when (new.raw_user_meta_data ->> 'terms')::boolean then now() end);
  return new;
end $$;
drop trigger if exists on_auth_user_created on auth.users;
create trigger on_auth_user_created after insert on auth.users for each row execute function public.handle_new_user();

-- helpers used by the policies
create or replace function public.is_mod() returns boolean language sql stable security definer set search_path = public as $$
  select exists (select 1 from public.profiles where id = auth.uid() and role in ('mod', 'admin'));
$$;
create or replace function public.can_social() returns boolean language sql stable security definer set search_path = public as $$
  select exists (select 1 from public.profiles where id = auth.uid() and age_ok and terms_at is not null
                 and (banned_until is null or banned_until < now()));
$$;

-- ============================================================ 1) private sync (settings, themes, cheats, backups)
create table if not exists public.user_files (
  id bigint generated always as identity primary key,
  user_id uuid not null default auth.uid() references public.profiles (id) on delete cascade,
  kind text not null check (kind in ('settings', 'theme', 'cheats', 'backup', 'other')),
  name text not null check (char_length(name) between 1 and 120),
  size bigint not null check (size >= 0),
  sha256 text,
  updated_at timestamptz not null default now(),
  unique (user_id, kind, name)
);
alter table public.user_files enable row level security;
drop policy if exists "own files" on public.user_files;
create policy "own files" on public.user_files for all to authenticated using (user_id = auth.uid()) with check (user_id = auth.uid());

create or replace function public.check_quota() returns trigger language plpgsql security definer set search_path = public as $$
declare used bigint; lim public.app_limits;
begin
  select * into lim from public.app_limits where id = 1;
  if new.size > lim.max_file then raise exception 'file too big (max % bytes)', lim.max_file; end if;
  select coalesce(sum(size), 0) into used from public.user_files where user_id = new.user_id and id is distinct from new.id;
  if used + new.size > lim.user_quota then raise exception 'cloud space full (% of % bytes)', used, lim.user_quota; end if;
  new.updated_at := now();
  return new;
end $$;
drop trigger if exists user_files_quota on public.user_files;
create trigger user_files_quota before insert or update on public.user_files for each row execute function public.check_quota();

-- ============================================================ 4) groups
create table if not exists public.groups (
  id uuid primary key default gen_random_uuid(),
  name text not null check (char_length(name) between 3 and 40),
  description text check (char_length(description) <= 300),
  is_private boolean not null default true,
  invite_code text not null unique default substr(replace(gen_random_uuid()::text, '-', ''), 1, 12),
  owner uuid not null default auth.uid() references public.profiles (id) on delete cascade,
  created_at timestamptz not null default now()
);
create table if not exists public.group_members (
  group_id uuid not null references public.groups (id) on delete cascade,
  user_id uuid not null references public.profiles (id) on delete cascade,
  role text not null default 'member' check (role in ('owner', 'admin', 'member')),
  joined_at timestamptz not null default now(),
  primary key (group_id, user_id)
);
alter table public.groups enable row level security;
alter table public.group_members enable row level security;

create or replace function public.is_member(g uuid) returns boolean language sql stable security definer set search_path = public as $$
  select exists (select 1 from public.group_members where group_id = g and user_id = auth.uid());
$$;
create or replace function public.is_group_admin(g uuid) returns boolean language sql stable security definer set search_path = public as $$
  select exists (select 1 from public.group_members where group_id = g and user_id = auth.uid() and role in ('owner', 'admin'));
$$;

drop policy if exists "groups visible: public ones, mine, or to mods" on public.groups;
create policy "groups visible: public ones, mine, or to mods" on public.groups for select to authenticated
  using (not is_private or public.is_member(id) or public.is_mod());
drop policy if exists "create a group" on public.groups;
create policy "create a group" on public.groups for insert to authenticated with check (owner = auth.uid() and public.can_social());
drop policy if exists "group admins edit" on public.groups;
create policy "group admins edit" on public.groups for update to authenticated using (public.is_group_admin(id));
drop policy if exists "owner or mods delete" on public.groups;
create policy "owner or mods delete" on public.groups for delete to authenticated using (owner = auth.uid() or public.is_mod());

drop policy if exists "members see the members" on public.group_members;
create policy "members see the members" on public.group_members for select to authenticated using (public.is_member(group_id) or public.is_mod());
drop policy if exists "leave a group" on public.group_members;
create policy "leave a group" on public.group_members for delete to authenticated
  using (user_id = auth.uid() or public.is_group_admin(group_id) or public.is_mod());

-- the creator becomes the owner
create or replace function public.group_add_owner() returns trigger language plpgsql security definer set search_path = public as $$
begin insert into public.group_members (group_id, user_id, role) values (new.id, new.owner, 'owner'); return new; end $$;
drop trigger if exists groups_owner on public.groups;
create trigger groups_owner after insert on public.groups for each row execute function public.group_add_owner();

-- join a public group by id, or a private one by its invite code
create or replace function public.join_group(p_group uuid default null, p_code text default null) returns uuid
language plpgsql security definer set search_path = public as $$
declare g public.groups;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  if p_code is not null then select * into g from public.groups where invite_code = p_code;
  else select * into g from public.groups where id = p_group and not is_private; end if;
  if g.id is null then raise exception 'group not found'; end if;
  insert into public.group_members (group_id, user_id) values (g.id, auth.uid()) on conflict do nothing;
  return g.id;
end $$;

-- ============================================================ 5) chat (global room + group rooms)
create table if not exists public.messages (
  id bigint generated always as identity primary key,
  group_id uuid references public.groups (id) on delete cascade,      -- null = the global room
  user_id uuid not null default auth.uid() references public.profiles (id) on delete cascade,
  body text not null check (char_length(body) between 1 and 500),
  created_at timestamptz not null default now(),
  deleted boolean not null default false
);
create index if not exists messages_room_time on public.messages (group_id, created_at desc);
alter table public.messages enable row level security;
drop policy if exists "read the global room and my groups" on public.messages;
create policy "read the global room and my groups" on public.messages for select to authenticated
  using (public.can_social() and (group_id is null or public.is_member(group_id) or public.is_mod()));
drop policy if exists "write when allowed" on public.messages;
create policy "write when allowed" on public.messages for insert to authenticated
  with check (user_id = auth.uid() and public.can_social() and (group_id is null or public.is_member(group_id)));
drop policy if exists "delete own, or as group admin / mod" on public.messages;
create policy "delete own, or as group admin / mod" on public.messages for update to authenticated
  using (user_id = auth.uid() or public.is_mod() or (group_id is not null and public.is_group_admin(group_id)));

-- anti-spam: at most 5 messages in 10 seconds per user
create or replace function public.msg_rate() returns trigger language plpgsql security definer set search_path = public as $$
begin
  if (select count(*) from public.messages where user_id = new.user_id and created_at > now() - interval '10 seconds') >= 5 then
    raise exception 'slow down';
  end if;
  return new;
end $$;
drop trigger if exists messages_rate on public.messages;
create trigger messages_rate before insert on public.messages for each row execute function public.msg_rate();

-- live delivery to PS Play
do $$ begin   -- re-runnable: add the table to realtime only once
  if not exists (select 1 from pg_publication_tables where pubname = 'supabase_realtime' and schemaname = 'public' and tablename = 'messages') then
    alter publication supabase_realtime add table public.messages;
  end if;
end $$;

-- ============================================================ 3) sharing (saves, cheats, themes, settings)
create table if not exists public.shares (
  id uuid primary key default gen_random_uuid(),
  owner uuid not null default auth.uid() references public.profiles (id) on delete cascade,
  kind text not null check (kind in ('save', 'cheats', 'theme', 'settings')),
  title text not null check (char_length(title) between 3 and 80),
  description text check (char_length(description) <= 500),
  title_id text check (title_id ~ '^[A-Z]{4}[0-9]{5}$'),       -- the game it belongs to (saves, cheats)
  group_id uuid references public.groups (id) on delete cascade, -- null = public
  size bigint not null check (size >= 0),
  downloads int not null default 0,
  created_at timestamptz not null default now()
);
alter table public.shares enable row level security;
drop policy if exists "public shares, or my groups" on public.shares;
create policy "public shares, or my groups" on public.shares for select to authenticated
  using (public.can_social() and (group_id is null or public.is_member(group_id) or public.is_mod()));
drop policy if exists "share when allowed" on public.shares;
create policy "share when allowed" on public.shares for insert to authenticated
  with check (owner = auth.uid() and public.can_social() and (group_id is null or public.is_member(group_id))
              and size <= (select max_file from public.app_limits where id = 1));
drop policy if exists "remove own, or as mod" on public.shares;
create policy "remove own, or as mod" on public.shares for delete to authenticated using (owner = auth.uid() or public.is_mod());

create or replace function public.share_downloaded(p_share uuid) returns void language sql security definer set search_path = public as $$
  update public.shares set downloads = downloads + 1 where id = p_share;
$$;

-- ============================================================ safety: blocks, reports, moderation
create table if not exists public.blocks (
  blocker uuid not null default auth.uid() references public.profiles (id) on delete cascade,
  blocked uuid not null references public.profiles (id) on delete cascade,
  created_at timestamptz not null default now(),
  primary key (blocker, blocked)
);
alter table public.blocks enable row level security;
drop policy if exists "own blocks" on public.blocks;
create policy "own blocks" on public.blocks for all to authenticated using (blocker = auth.uid()) with check (blocker = auth.uid());

create table if not exists public.reports (
  id bigint generated always as identity primary key,
  reporter uuid not null default auth.uid() references public.profiles (id) on delete cascade,
  target_user uuid references public.profiles (id) on delete cascade,
  message_id bigint references public.messages (id) on delete set null,
  share_id uuid references public.shares (id) on delete set null,
  reason text not null check (char_length(reason) between 3 and 500),
  status text not null default 'open' check (status in ('open', 'done', 'dismissed')),
  created_at timestamptz not null default now()
);
alter table public.reports enable row level security;
drop policy if exists "anyone signed in reports" on public.reports;
create policy "anyone signed in reports" on public.reports for insert to authenticated with check (reporter = auth.uid());
drop policy if exists "mods read and handle" on public.reports;
create policy "mods read and handle" on public.reports for select to authenticated using (public.is_mod());
drop policy if exists "mods update" on public.reports;
create policy "mods update" on public.reports for update to authenticated using (public.is_mod());

create or replace function public.ban_user(p_user uuid, p_days int) returns void language plpgsql security definer set search_path = public as $$
begin
  if not public.is_mod() then raise exception 'moderators only'; end if;
  update public.profiles set banned_until = now() + make_interval(days => greatest(p_days, 1)) where id = p_user and role = 'user';
end $$;

-- ============================================================ GDPR: delete my account and everything in it
create or replace function public.delete_my_account() returns void language plpgsql security definer set search_path = public, storage as $$
declare uid uuid := auth.uid();
begin
  if uid is null then raise exception 'not signed in'; end if;
  delete from storage.objects where bucket_id in ('userdata', 'shared') and owner = uid;
  delete from auth.users where id = uid;   -- cascades to profiles and every table above
end $$;

-- ============================================================ file storage (buckets + rules)
insert into storage.buckets (id, name, public) values ('userdata', 'userdata', false) on conflict do nothing;
insert into storage.buckets (id, name, public) values ('shared', 'shared', false) on conflict do nothing;
-- userdata/<uid>/...: only the owner
drop policy if exists "userdata owner" on storage.objects;
create policy "userdata owner" on storage.objects for all to authenticated
  using (bucket_id = 'userdata' and (storage.foldername(name))[1] = auth.uid()::text)
  with check (bucket_id = 'userdata' and (storage.foldername(name))[1] = auth.uid()::text);
-- shared/<share id>/...: written by its owner, read by whoever can see the share row
drop policy if exists "shared write own" on storage.objects;
create policy "shared write own" on storage.objects for insert to authenticated
  with check (bucket_id = 'shared' and exists (select 1 from public.shares s where s.id::text = (storage.foldername(name))[1] and s.owner = auth.uid()));
drop policy if exists "shared read visible" on storage.objects;
create policy "shared read visible" on storage.objects for select to authenticated
  using (bucket_id = 'shared' and exists (select 1 from public.shares s where s.id::text = (storage.foldername(name))[1]));
drop policy if exists "shared delete own" on storage.objects;
create policy "shared delete own" on storage.objects for delete to authenticated
  using (bucket_id = 'shared' and (owner = auth.uid() or public.is_mod()));

-- ============================================================ zero-cost housekeeping (pg_cron, available on the free plan)
-- keeps the database under the free 500 MB and the files under the free 1 GB
create extension if not exists pg_cron;
-- chat: messages older than 30 days go (the global room grows fastest)
select cron.schedule('psplay-clean-messages', '15 3 * * *', $$delete from public.messages where created_at < now() - interval '30 days'$$);
-- shares nobody downloaded in 90 days go, with their files
select cron.schedule('psplay-clean-shares', '30 3 * * *', $$
  delete from storage.objects o using public.shares s
   where o.bucket_id = 'shared' and (storage.foldername(o.name))[1] = s.id::text
     and s.created_at < now() - interval '90 days' and s.downloads = 0;
  delete from public.shares where created_at < now() - interval '90 days' and downloads = 0;
$$);
-- closed reports older than 60 days go
select cron.schedule('psplay-clean-reports', '45 3 * * *', $$delete from public.reports where status <> 'open' and created_at < now() - interval '60 days'$$);

-- ============================================================ explicit grants (Supabase checks table grants BEFORE Row Level Security)
-- harmless if the project already grants these; RLS above still decides row by row what each user may touch
grant usage on schema public to anon, authenticated;
grant select on public.app_limits to authenticated;
grant select, update on public.profiles to authenticated;
grant select, insert, update, delete on public.user_files, public.groups, public.group_members, public.messages,
      public.shares, public.blocks to authenticated;
grant select, insert, update on public.reports to authenticated;
grant execute on function public.join_group(uuid, text), public.share_downloaded(uuid), public.delete_my_account(),
      public.ban_user(uuid, int), public.is_mod(), public.can_social(), public.is_member(uuid), public.is_group_admin(uuid)
      to authenticated;

-- ============================================================ unique usernames, whatever the case (b43)
-- "Marco" and "marco" are the same name: only one account can have it
create unique index if not exists profiles_username_lower_idx on public.profiles (lower(username));
-- PS Play asks this BEFORE creating the account, to say "username already taken, choose another"
create or replace function public.username_available(p_name text) returns boolean
language sql stable security definer set search_path = public as $$
  select p_name ~ '^[A-Za-z0-9_]{3,20}$'
     and not exists (select 1 from public.profiles where lower(username) = lower(p_name));
$$;
grant execute on function public.username_available(text) to anon, authenticated;
