-- PS Play Social: chat private tra amici (aggiornamento b47)
-- Supabase > SQL Editor > + (nuova query vuota) > incolla TUTTO questo file > Run. Rieseguibile.
-- Serve prima supabase_update_social_b.sql (amicizie, avatar_v, last_seen).

-- una chat privata = un gruppo privato di due persone, segnato is_dm
alter table public.groups add column if not exists is_dm boolean not null default false;

-- apre (o crea) la chat privata con un amico: solo tra amici, mai se uno dei due ha bloccato l'altro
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
  select gr.id into g from public.groups gr
    join public.group_members m1 on m1.group_id = gr.id and m1.user_id = me
    join public.group_members m2 on m2.group_id = gr.id and m2.user_id = p_user
    where gr.is_dm limit 1;
  if g is not null then return g; end if;
  insert into public.groups (name, is_private, is_dm, owner) values ('private chat', true, true, me) returning id into g;
  -- il trigger groups_owner ha gia' aggiunto me come proprietario
  insert into public.group_members (group_id, user_id, role) values (g, p_user, 'member') on conflict do nothing;
  return g;
end $$;
grant execute on function public.dm_open(uuid) to authenticated;

-- le mie chat private, con l'altra persona
create or replace function public.my_dms()
returns table (group_id uuid, user_id uuid, username text, avatar_v bigint, online boolean)
language sql stable security definer set search_path = public as $$
  select gr.id, p.id, p.username, p.avatar_v, coalesce(p.last_seen > now() - interval '2 minutes', false)
  from public.groups gr
  join public.group_members mine on mine.group_id = gr.id and mine.user_id = auth.uid()
  join public.group_members other on other.group_id = gr.id and other.user_id <> auth.uid()
  join public.profiles p on p.id = other.user_id
  where gr.is_dm
  order by gr.created_at desc;
$$;
grant execute on function public.my_dms() to authenticated;

-- le chat private non sono mai tra i gruppi pubblici e nessuno ci entra con un codice
create or replace function public.join_group(p_group uuid default null, p_code text default null) returns uuid
language plpgsql security definer set search_path = public as $$
declare g public.groups;
begin
  if not public.can_social() then raise exception 'social features not enabled for this account'; end if;
  if p_code is not null then select * into g from public.groups where invite_code = p_code and not is_dm;
  else select * into g from public.groups where id = p_group and not is_private and not is_dm; end if;
  if g.id is null then raise exception 'group not found'; end if;
  insert into public.group_members (group_id, user_id) values (g.id, auth.uid()) on conflict do nothing;
  return g.id;
end $$;
grant execute on function public.join_group(uuid, text) to authenticated;
