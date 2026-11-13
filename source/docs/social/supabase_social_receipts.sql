-- PS Play Social: read receipts ("seen" ticks) for groups and private chats. Run once in Supabase > SQL Editor.
-- chat_reads (mark_read) already keeps how far each person has read each chat; its rule lets everyone read only their
-- own rows, so the sender cannot see who has read. room_seen tells the members of a chat how far the OTHER members
-- have read it - never for the global chat, never to someone outside the chat - and read_receipts lets a person turn it
-- off: then nobody sees how far they read, and they see nobody's (reciprocal, as in the messaging apps).
alter table public.profiles add column if not exists read_receipts boolean not null default true;

create or replace function public.set_read_receipts(p boolean) returns void
language plpgsql security definer set search_path = public as $$
begin
  if auth.uid() is null then raise exception 'not allowed'; end if;
  update public.profiles set read_receipts = coalesce(p, true) where id = auth.uid();
end $$;
revoke all on function public.set_read_receipts(boolean) from public, anon;
grant execute on function public.set_read_receipts(boolean) to authenticated;

create or replace function public.room_seen(p_group uuid)
returns table (user_id uuid, last_id bigint)
language sql stable security definer set search_path = public as $$
  select r.user_id, r.last_id
  from public.chat_reads r
  join public.profiles p on p.id = r.user_id and p.read_receipts
  where p_group is not null
    and r.room = p_group::text
    and r.user_id <> auth.uid()
    and exists (select 1 from public.group_members me where me.group_id = p_group and me.user_id = auth.uid())
    and exists (select 1 from public.group_members gm where gm.group_id = p_group and gm.user_id = r.user_id)
    and coalesce((select read_receipts from public.profiles where id = auth.uid()), true);
$$;
revoke all on function public.room_seen(uuid) from public, anon;
grant execute on function public.room_seen(uuid) to authenticated;
