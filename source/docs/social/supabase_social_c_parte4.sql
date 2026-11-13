-- PS Play Social C - PARTE 4 di 7. Esegui le parti IN ORDINE (1, 2, 3...): SQL Editor > New query > incolla > Run.
-- Ogni parte si puo' rieseguire. Alla fine di ogni parte compare una riga 'parte 4 ok'.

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
select 'parte 4 di 7 ok' as risultato;
