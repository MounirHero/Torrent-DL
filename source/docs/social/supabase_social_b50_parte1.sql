-- PS Play Social b50 - PARTE 1 di 4: 1 stato, regole e gruppi
-- Esegui le parti in ordine: 1, 2, 3, 4. Ognuna si puo' rieseguire.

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
