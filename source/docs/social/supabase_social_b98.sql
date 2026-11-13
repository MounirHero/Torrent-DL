-- PS Play b98: moderazione per gli amministratori e i moderatori dell'app (public.profiles.role = 'admin' o 'mod').
-- Da eseguire una volta in Supabase > SQL Editor (progetto pqqzrlanoasnpivmniiz).
-- Gia' presenti sul server e usate da PS Play b98: is_mod(), ban_user(), message_delete()
-- (l'autore, un moderatore dell'app o della stanza).

-- 1) Eliminare un gruppo: il suo proprietario o un moderatore dell'app.
--    Messaggi, membri, file e ban della stanza se ne vanno con lui (on delete cascade).
create or replace function public.group_delete(p_group uuid) returns void
language plpgsql security definer set search_path = public as $$
declare g public.groups;
begin
  select * into g from public.groups where id = p_group;
  if g.id is null then raise exception 'group not found'; end if;
  if g.is_dm then raise exception 'a private chat is not a group'; end if;
  if not (g.owner = auth.uid() or public.is_mod()) then raise exception 'only its owner or a moderator'; end if;
  delete from public.groups where id = p_group;
end $$;
revoke all on function public.group_delete(uuid) from public, anon;
grant execute on function public.group_delete(uuid) to authenticated;

-- 2) Togliere un ban (ban_user imposta profiles.banned_until).
create or replace function public.unban_user(p_user uuid) returns void
language plpgsql security definer set search_path = public as $$
begin
  if not public.is_mod() then raise exception 'moderators only'; end if;
  update public.profiles set banned_until = null where id = p_user;
end $$;
revoke all on function public.unban_user(uuid) from public, anon;
grant execute on function public.unban_user(uuid) to authenticated;

-- 3) Tu come amministratore: togli i due trattini e scrivi il tuo nome utente di PS Play (una volta sola).
--    PS Play mostra le voci di moderazione quando is_mod() risponde true.
update public.profiles set role = 'admin' where lower(username) = lower('INSIDEMATRIXDEV');

-- Verifica: chi e' amministratore o moderatore.
select username, role from public.profiles where role in ('mod', 'admin');
