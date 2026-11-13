-- PS Play b100: "Private messages from" (Settings > Social). Run once in Supabase > SQL Editor.
-- Private chats were already friends-only (dm_open); this lets a person refuse them altogether.
alter table public.profiles add column if not exists dm_from text not null default 'friends'
  check (dm_from in ('friends', 'nobody'));

create or replace function public.set_dm_from(p text) returns void
language plpgsql security definer set search_path = public as $$
begin
  if auth.uid() is null then raise exception 'not allowed'; end if;
  if p not in ('friends', 'nobody') then raise exception 'bad value'; end if;
  update public.profiles set dm_from = p where id = auth.uid();
end $$;
revoke all on function public.set_dm_from(text) from public, anon;
grant execute on function public.set_dm_from(text) to authenticated;

-- dm_open as in supabase_update_social_b47.sql, + the other person's choice
create or replace function public.dm_open(p_user uuid) returns uuid
language plpgsql security definer set search_path = public as $$
declare
  me uuid := auth.uid();
  g uuid;
begin
  if me is null or p_user is null or p_user = me then raise exception 'not allowed'; end if;
  if not public.can_social() then raise exception 'social not allowed for this account'; end if;
  if exists (select 1 from public.blocks where (blocker = me and blocked = p_user) or (blocker = p_user and blocked = me)) then
    raise exception 'blocked';
  end if;
  if not exists (select 1 from public.friendships where a = least(me, p_user) and b = greatest(me, p_user) and accepted) then
    raise exception 'only friends can chat in private';
  end if;
  if (select dm_from from public.profiles where id = p_user) = 'nobody' then
    raise exception 'this person does not take private messages';
  end if;
  select gr.id into g from public.groups gr
    join public.group_members m1 on m1.group_id = gr.id and m1.user_id = me
    join public.group_members m2 on m2.group_id = gr.id and m2.user_id = p_user
    where gr.is_dm limit 1;
  if g is not null then return g; end if;
  insert into public.groups (name, is_private, is_dm, owner) values ('private chat', true, true, me) returning id into g;
  insert into public.group_members (group_id, user_id, role) values (g, p_user, 'member') on conflict do nothing;
  return g;
end $$;
grant execute on function public.dm_open(uuid) to authenticated;
