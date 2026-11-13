-- PS Play Social C - PARTE 3 di 7. Esegui le parti IN ORDINE (1, 2, 3...): SQL Editor > New query > incolla > Run.
-- Ogni parte si puo' rieseguire. Alla fine di ogni parte compare una riga 'parte 3 ok'.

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
select 'parte 3 di 7 ok' as risultato;
