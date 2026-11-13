-- PS Play Social: nomi utente unici (aggiornamento b43)
-- Supabase > SQL Editor > + (nuova query vuota) > incolla TUTTO questo file > Run

create unique index if not exists profiles_username_lower_idx
  on public.profiles (lower(username));

create or replace function public.username_available(p_name text)
returns boolean
language sql stable security definer
set search_path = public
as $$
  select p_name ~ '^[A-Za-z0-9_]{3,20}$'
     and not exists (
       select 1 from public.profiles
       where lower(username) = lower(p_name)
     );
$$;

grant execute on function public.username_available(text)
  to anon, authenticated;
