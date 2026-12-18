"""One-shot adapter. Only receives a user-selected URL or a 10-second WAV on stdin."""
import asyncio
import json
import sys
from urllib.parse import urlparse


def resolve(url):
    from yt_dlp import YoutubeDL
    options = dict(quiet=True, no_warnings=True, noplaylist=True, playlistend=1,
                   skip_download=True, socket_timeout=12, retries=1, extractor_retries=1,
                   format="bestaudio/best", cachedir=False)
    if urlparse(url).scheme not in ("http", "https"):
        raise ValueError("Нужна публичная ссылка")
    with YoutubeDL(options) as client:
        info = client.extract_info(url, download=False)
        if info and info.get("entries"):
            info = next(iter(info["entries"]), None)
        direct = (info or {}).get("url", "")
        if urlparse(direct).scheme not in ("http", "https"):
            raise ValueError("Нет доступного аудиопотока")
        return {"stream": direct, "duration": info.get("duration") or 0}


async def identify(wav):
    from shazamio import Shazam
    client = Shazam()
    try:
        result = await asyncio.wait_for(client.recognize(wav), 32)
    finally:
        await client.close()
    track = result.get("track") or {}
    title = track.get("title", "")
    if not result.get("matches") or not title or title.lower().startswith("test invalid"):
        return {}
    meta = {item["title"].lower(): item.get("text", "") for part in track.get("sections", [])
            for item in part.get("metadata", []) if item.get("title")}
    return dict(title=title, artist=track.get("subtitle", ""), album=meta.get("album",""),
                released=meta.get("released",""), genre=(track.get("genres") or {}).get("primary",""),
                artwork=(track.get("images") or {}).get("coverart",""), url=track.get("url",""))


def failure(exc):
    from aiohttp import ClientError
    from shazamio.exceptions import BadContentType, BadResponseStatus
    from yt_dlp.utils import DownloadError
    if isinstance(exc, (TimeoutError, ConnectionError, ClientError, BadResponseStatus, BadContentType)):
        return "network"
    if isinstance(exc, DownloadError):
        message = str(exc).lower()
        if any(s in message for s in ("timed out", "connection", "getaddrinfo", "http error",
                                       "resolve host", "network", "dns", "name resolution")):
            return "network"
        return "source"
    if isinstance(exc, ValueError) and sys.argv[1] == "resolve":
        return "source"
    return "helper"


if __name__ == "__main__":
    try:
        data = sys.stdin.buffer.read()
        result = resolve(data.decode("utf8")) if sys.argv[1] == "resolve" else asyncio.run(identify(data))
    except Exception as exc:
        result = {"error": failure(exc)}
    print(json.dumps(result, ensure_ascii=True), flush=True)
