import asyncio, websockets
async def h(ws):
    await ws.send("hello from server")
    async for m in ws:
        await ws.send(("echo: " + m) if isinstance(m, str) else m[::-1])
async def main():
    async with websockets.serve(h, "127.0.0.1", 8765):
        await asyncio.Future()
asyncio.run(main())
