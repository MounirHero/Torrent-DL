-- PS Play Social: foto profilo, membri, online, amici e profilo (aggiornamento b46, pagine in stile B)
-- Supabase > SQL Editor > + (nuova query vuota) > incolla TUTTO questo file > Run. Si puo' rieseguire senza danni.
-- Contiene anche l'aggiornamento della foto profilo (colonna avatar_v, contenitore "avatars", set_avatar_v): va bene
-- anche se era gia' stato eseguito. Senza questo file PS Play funziona lo stesso: nasconde solo foto, membri, online,
-- amici e biografia.

-- ============================================================ foto profilo
-- la versione della foto (cambia a ogni nuova foto: le immagini vecchie non restano in cache)
alter table public.profiles add column if not exists avatar_v bigint not null default 0;

-- il contenitore delle foto: pubblico in lettura (le foto profilo le vedono tutti)
insert into storage.buckets (id, name, public, file_size_limit, allowed_mime_types)
values ('avatars', 'avatars', true, 262144, array['image/jpeg'])
on conflict (id) do update set public = true, file_size_limit = 262144, allowed_mime_types = array['image/jpeg'];

-- ognuno scrive solo la sua foto: avatars/<il proprio id>.jpg
drop policy if exists "avatar own insert" on storage.objects;
create policy "avatar own insert" on storage.objects for insert to authenticated
  with check (bucket_id = 'avatars' and name = auth.uid()::text || '.jpg');
drop policy if exists "avatar own update" on storage.objects;
create policy "avatar own update" on storage.objects for update to authenticated
  using (bucket_id = 'avatars' and name = auth.uid()::text || '.jpg');
drop policy if exists "avatar own delete" on storage.objects;
create policy "avatar own delete" on storage.objects for delete to authenticated
  using (bucket_id = 'avatars' and name = auth.uid()::text || '.jpg');
drop policy if exists "avatar public read" on storage.objects;
create policy "avatar public read" on storage.objects for select
  using (bucket_id = 'avatars');

-- PS Play aggiorna la versione SOLO con questa funzione: cambia solo avatar_v e solo per chi la chiama
create or replace function public.set_avatar_v(p_v bigint) returns void
language sql security definer set search_path = public as $$
  update public.profiles set avatar_v = p_v where id = auth.uid();
$$;
grant execute on function public.set_avatar_v(bigint) to authenticated;

-- ============================================================ profilo: biografia e ultima presenza
alter table public.profiles add column if not exists bio text check (char_length(bio) <= 150);
alter table public.profiles add column if not exists last_seen timestamptz;

-- la biografia si cambia SOLO con questa funzione: tocca solo bio e solo il profilo di chi la chiama
create or replace function public.set_bio(p_bio text) returns void
language sql security definer set search_path = public as $$
  update public.profiles set bio = nullif(left(trim(coalesce(p_bio, '')), 150), '') where id = auth.uid();
$$;
grant execute on function public.set_bio(text) to authenticated;

-- "online" = PS Play Social aperto negli ultimi 2 minuti (PS Play la chiama ogni minuto mentre la pagina e' aperta)
create or replace function public.touch_presence() returns void
language sql security definer set search_path = public as $$
  update public.profiles set last_seen = now() where id = auth.uid();
$$;
grant execute on function public.touch_presence() to authenticated;

-- ============================================================ membri e online dei gruppi
-- una riga per gruppo visibile (pubblico, o di cui si e' membri) + una riga con gid null = la chat globale
create or replace function public.group_stats(p_groups uuid[])
returns table (gid uuid, members int, online int)
language sql stable security definer set search_path = public as $$
  select g.id, count(m.user_id)::int,
         (count(m.user_id) filter (where p.last_seen > now() - interval '2 minutes'))::int
  from public.groups g
  join public.group_members m on m.group_id = g.id
  join public.profiles p on p.id = m.user_id
  where g.id = any(coalesce(p_groups, '{}'::uuid[]))
    and (not g.is_private or public.is_member(g.id) or public.is_mod())
  group by g.id
  union all
  select null::uuid, (select count(*) from public.profiles)::int,
         (select count(*) from public.profiles where last_seen > now() - interval '2 minutes')::int;
$$;
grant execute on function public.group_stats(uuid[]) to authenticated;

-- i membri di un gruppo visibile, prima chi e' online
create or replace function public.group_people(p_group uuid)
returns table (user_id uuid, username text, avatar_v bigint, role text, online boolean)
language sql stable security definer set search_path = public as $$
  select p.id, p.username, p.avatar_v, m.role, coalesce(p.last_seen > now() - interval '2 minutes', false)
  from public.group_members m
  join public.profiles p on p.id = m.user_id
  join public.groups g on g.id = m.group_id
  where m.group_id = p_group and (not g.is_private or public.is_member(p_group) or public.is_mod())
  order by coalesce(p.last_seen > now() - interval '2 minutes', false) desc, m.joined_at
  limit 100;
$$;
grant execute on function public.group_people(uuid) to authenticated;

-- ============================================================ amici
-- una riga per coppia (a < b); requested_by = chi ha chiesto; accepted = amici. Si legge solo la propria; si cambia
-- solo con le funzioni qui sotto (nessuna regola di insert / update / delete diretti)
create table if not exists public.friendships (
  a uuid not null references public.profiles (id) on delete cascade,
  b uuid not null references public.profiles (id) on delete cascade,
  requested_by uuid not null references public.profiles (id) on delete cascade,
  accepted boolean not null default false,
  created_at timestamptz not null default now(),
  primary key (a, b),
  check (a < b)
);
alter table public.friendships enable row level security;
drop policy if exists "own friendships" on public.friendships;
create policy "own friendships" on public.friendships for select to authenticated using (auth.uid() in (a, b));

-- chiede l'amicizia (o accetta, se l'altro l'aveva gia' chiesta): risponde 'sent' o 'friends'
create or replace function public.friend_request(p_user uuid) returns text
language plpgsql security definer set search_path = public as $$
declare
  me uuid := auth.uid();
  lo uuid;
  hi uuid;
  f public.friendships;
begin
  if me is null or p_user is null or p_user = me then raise exception 'not allowed'; end if;
  if not public.can_social() then raise exception 'social not allowed for this account'; end if;
  if exists (select 1 from public.blocks where (blocker = me and blocked = p_user) or (blocker = p_user and blocked = me)) then
    raise exception 'blocked';
  end if;
  if (select count(*) from public.friendships where requested_by = me and not accepted and created_at > now() - interval '1 day') >= 30 then
    raise exception 'too many requests today';
  end if;
  lo := least(me, p_user);
  hi := greatest(me, p_user);
  select * into f from public.friendships where a = lo and b = hi;
  if not found then
    insert into public.friendships (a, b, requested_by) values (lo, hi, me);
    return 'sent';
  end if;
  if not f.accepted and f.requested_by <> me then
    update public.friendships set accepted = true where a = lo and b = hi;
    return 'friends';
  end if;
  return case when f.accepted then 'friends' else 'sent' end;
end $$;
grant execute on function public.friend_request(uuid) to authenticated;

-- risponde a una richiesta ricevuta: true accetta, false rifiuta
create or replace function public.friend_answer(p_user uuid, p_accept boolean) returns void
language plpgsql security definer set search_path = public as $$
declare me uuid := auth.uid();
begin
  if p_accept then
    update public.friendships set accepted = true
      where a = least(me, p_user) and b = greatest(me, p_user) and requested_by = p_user;
  else
    delete from public.friendships
      where a = least(me, p_user) and b = greatest(me, p_user) and not accepted and requested_by = p_user;
  end if;
end $$;
grant execute on function public.friend_answer(uuid, boolean) to authenticated;

-- toglie un amico o annulla una richiesta inviata
create or replace function public.friend_remove(p_user uuid) returns void
language sql security definer set search_path = public as $$
  delete from public.friendships where a = least(auth.uid(), p_user) and b = greatest(auth.uid(), p_user);
$$;
grant execute on function public.friend_remove(uuid) to authenticated;

-- i miei amici e le richieste: state = 'request' (ricevuta), 'friend', 'sent' (inviata), in quest'ordine
create or replace function public.my_friends()
returns table (user_id uuid, username text, avatar_v bigint, bio text, state text, online boolean)
language sql stable security definer set search_path = public as $$
  select p.id, p.username, p.avatar_v, p.bio,
         case when f.accepted then 'friend' when f.requested_by = auth.uid() then 'sent' else 'request' end,
         coalesce(p.last_seen > now() - interval '2 minutes', false)
  from public.friendships f
  join public.profiles p on p.id = case when f.a = auth.uid() then f.b else f.a end
  where auth.uid() in (f.a, f.b)
  order by case when f.accepted then 1 when f.requested_by = auth.uid() then 2 else 0 end, p.username;
$$;
grant execute on function public.my_friends() to authenticated;
