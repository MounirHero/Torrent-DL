-- PS Play Social b50 - PARTE 4 di 4: 4 pulizia automatica
-- Esegui le parti in ordine: 1, 2, 3, 4. Ognuna si puo' rieseguire.

create table if not exists public.social_meta (k text primary key, t timestamptz);

create or replace function public.social_housekeep() returns text
language plpgsql security definer set search_path = public as $$
declare last timestamptz; n1 int := 0; n2 int := 0; n3 int := 0;
begin
  select t into last from public.social_meta where k = 'housekeep';
  if last is not null and last > now() - interval '12 hours' then return 'not yet'; end if;
  insert into public.social_meta (k, t) values ('housekeep', now()) on conflict (k) do update set t = now();
  -- chat: older than 180 days, and every room keeps at most its last 3000 messages
  delete from public.messages where created_at < now() - interval '180 days';
  get diagnostics n1 = row_count;
  delete from public.messages m using (
    select id from (select id, row_number() over (partition by group_id order by id desc) rn from public.messages) x where x.rn > 3000
  ) old where m.id = old.id;
  delete from public.notifications where created_at < now() - interval '45 days' or (read and created_at < now() - interval '10 days');
  get diagnostics n2 = row_count;
  delete from public.posts where (deleted and created_at < now() - interval '7 days') or created_at < now() - interval '365 days';
  get diagnostics n3 = row_count;
  return format('messages %s, notifications %s, posts %s', n1, n2, n3);
end $$;

grant execute on function public.social_housekeep() to authenticated;
