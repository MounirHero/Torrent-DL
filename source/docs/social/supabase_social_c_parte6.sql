-- PS Play Social C - PARTE 6 di 7. Esegui le parti IN ORDINE (1, 2, 3...): SQL Editor > New query > incolla > Run.
-- Ogni parte si puo' rieseguire. Alla fine di ogni parte compare una riga 'parte 6 ok'.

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
select 'parte 6 di 7 ok' as risultato;
