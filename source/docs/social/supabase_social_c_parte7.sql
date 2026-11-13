-- PS Play Social C - PARTE 7 di 7. Esegui le parti IN ORDINE (1, 2, 3...): SQL Editor > New query > incolla > Run.
-- Ogni parte si puo' rieseguire. Alla fine di ogni parte compare una riga 'parte 7 ok'.

-- ============================================================ 7) account removal that works again
-- PS Play deletes the files first (my_storage_objects + the Storage API), then calls this: the rows go with the profile
create or replace function public.my_storage_objects() returns table (bucket text, path text)
language sql stable security definer set search_path = public as $$
  select o.bucket_id, o.name from storage.objects o
  where (o.bucket_id = 'userdata' and (storage.foldername(o.name))[1] = auth.uid()::text)
     or (o.bucket_id = 'shared' and exists (select 1 from public.shares s where s.id::text = (storage.foldername(o.name))[1] and s.owner = auth.uid()))
     or (o.bucket_id = 'avatars' and o.name = auth.uid()::text || '.jpg')
  limit 500;
$$;
grant execute on function public.my_storage_objects() to authenticated;
create or replace function public.delete_my_account() returns void language plpgsql security definer set search_path = public as $$
declare uid uuid := auth.uid();
begin
  if uid is null then raise exception 'not signed in'; end if;
  delete from public.groups where owner = uid;         -- their rooms, with the rooms' files (to the trash)
  delete from auth.users where id = uid;               -- the profile and everything of theirs follows (on delete cascade)
end $$;
grant execute on function public.delete_my_account() to authenticated;

-- ============================================================ 8) cleaning (pg_cron if it is on; else PS Play calls social_housekeep)
create or replace function public.social_cleanup() returns text language plpgsql security definer set search_path = public as $$
declare n1 int := 0; n2 int := 0; n3 int := 0; n4 int := 0; lim public.app_limits;
begin
  select * into lim from public.app_limits where id = 1;
  -- files: expired ones go to the trash; the owners hear 3 days before
  insert into public.notifications (user_id, kind, actor, group_id, body)
    select s.owner, 'share_expiring', null, s.group_id, s.title from public.shares s
     where not s.pinned and s.expires_at between now() + interval '2 days' and now() + interval '3 days'
       and not exists (select 1 from public.notifications n where n.user_id = s.owner and n.kind = 'share_expiring' and n.body = s.title
                       and n.created_at > now() - interval '2 days');
  delete from public.shares where not pinned and expires_at < now();
  get diagnostics n1 = row_count;
  delete from public.shares where not verified and created_at < now() - interval '30 minutes';   -- uploads never confirmed
  delete from public.share_downloads where at < now() - interval '30 days';
  -- chat: 30 days, and at most 3000 messages a room
  delete from public.messages where created_at < now() - interval '30 days';
  get diagnostics n2 = row_count;
  delete from public.messages m using (
    select id from (select id, row_number() over (partition by group_id order by id desc) rn from public.messages) x where x.rn > 3000
  ) old where m.id = old.id;
  delete from public.notifications where created_at < now() - interval '30 days' or (read and created_at < now() - interval '10 days');
  get diagnostics n3 = row_count;
  delete from public.posts where (deleted and created_at < now() - interval '7 days') or created_at < now() - interval '365 days';
  delete from public.room_invites where created_at < now() - interval '14 days';
  delete from public.reports where status <> 'open' and created_at < now() - interval '60 days';
  get diagnostics n4 = row_count;
  return format('files %s, messages %s, notifications %s, reports %s', n1, n2, n3, n4);
end $$;
revoke execute on function public.social_cleanup() from public, anon, authenticated;

create or replace function public.social_housekeep() returns text
language plpgsql security definer set search_path = public as $$
declare last timestamptz;
begin
  select t into last from public.social_meta where k = 'housekeep';
  if last is not null and last > now() - interval '6 hours' then return 'not yet'; end if;
  insert into public.social_meta (k, t) values ('housekeep', now()) on conflict (k) do update set t = now();
  return public.social_cleanup();
end $$;
grant execute on function public.social_housekeep() to authenticated;

do $$ begin
  if exists (select 1 from pg_namespace where nspname = 'cron') then
    begin perform cron.unschedule('psplay-clean-shares'); exception when others then null; end;     -- it deleted storage rows: refused now
    begin perform cron.unschedule('psplay-clean-messages'); exception when others then null; end;
    begin perform cron.unschedule('psplay-social-cleanup'); exception when others then null; end;
    perform cron.schedule('psplay-social-cleanup', '20 * * * *', 'select public.social_cleanup()');
  end if;
exception when others then
  raise notice 'pg_cron not available: PS Play runs the cleaning (social_housekeep)';
end $$;

-- ============================================================ 9) grants for the new tables (RLS above decides row by row)
grant select on public.app_limits to authenticated;
revoke all on public.group_bans, public.room_invites, public.share_trash, public.share_downloads, public.message_reactions from anon;
select 'parte 7 di 7 ok' as risultato;
