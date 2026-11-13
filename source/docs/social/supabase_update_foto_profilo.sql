-- PS Play Social: foto profilo (aggiornamento b46)
-- Supabase > SQL Editor > + (nuova query vuota) > incolla TUTTO questo file > Run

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
