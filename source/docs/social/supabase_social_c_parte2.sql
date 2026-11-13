-- PS Play Social C - PARTE 2 di 7. Esegui le parti IN ORDINE (1, 2, 3...): SQL Editor > New query > incolla > Run.
-- Ogni parte si puo' rieseguire. Alla fine di ogni parte compare una riga 'parte 2 ok'.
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
select 'parte 2 di 7 ok' as risultato;
