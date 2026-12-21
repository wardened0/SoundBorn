"""One-shot adapter. Only receives a user-selected URL or a 10-second WAV on stdin."""
import asyncio
import json
import re
import sys
from urllib.parse import parse_qs, urlparse
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen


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


def search(query):
    from yt_dlp import YoutubeDL
    options = dict(quiet=True, no_warnings=True, noplaylist=True, playlistend=40,
                   skip_download=True, socket_timeout=12, retries=1, extractor_retries=1,
                   extract_flat=True, cachedir=False)
    with YoutubeDL(options) as client:
        info = client.extract_info("ytsearch40:" + query, download=False)
    rows = []
    for item in (info or {}).get("entries") or []:
        if not item or not item.get("id"):
            continue
        url = item.get("webpage_url") or "https://www.youtube.com/watch?v=" + item["id"]
        rows.append(dict(id=item["id"], title=item.get("title") or "", artist=item.get("channel") or item.get("uploader") or "YouTube",
                         duration=item.get("duration") or 0, artwork=item.get("thumbnail") or "",
                         url=url))
    return rows


def playlist_page(url):
    with urlopen(Request(url, headers={"User-Agent": "Mozilla/5.0"}), timeout=12) as response:
        data = response.read(12_000_001)
    if len(data) > 12_000_000:
        raise ValueError("Playlist response too large")
    return data.decode("utf8")


def spotify_playlist(source):
    match = re.fullmatch(r"/(?:intl-[a-zA-Z-]+/|embed/)?playlist/([A-Za-z0-9]{22})/?", source.path)
    if not match:
        raise ValueError("Invalid Spotify playlist")
    page = playlist_page("https://open.spotify.com/embed/playlist/" + match[1])
    data = re.search(r'<script\b[^>]*\bid="__NEXT_DATA__"[^>]*>(.*?)</script>', page, re.S)
    if not data:
        raise ValueError("Spotify playlist unavailable")
    info = json.loads(data[1])["props"]["pageProps"]["state"]["data"]["entity"]
    entries = info.get("trackList") or []
    rows = [dict(id=item["uri"].split(":")[-1], title=item.get("title"), artist=item.get("subtitle"),
                 duration_ms=item.get("duration")) for item in entries[:1000]
            if re.fullmatch(r"spotify:track:[A-Za-z0-9]{22}", item.get("uri") or "")]
    return dict(provider="Spotify", title=info.get("title"), tracks=rows, public_excerpt=True)


def yandex_playlist(source):
    uuid = r"(?:[a-z]{2}\.)?[a-fA-F0-9]{8}(?:-[a-fA-F0-9]{4}){3}-[a-fA-F0-9]{12}"
    match = re.fullmatch(rf"/(?:users/[\w.-]+/)?playlists/({uuid})/?", source.path)
    api = "https://api.music.yandex.net"
    if match:
        path = "/playlist/" + match[1]
    else:
        match = re.fullmatch(r"/(?:users/([a-zA-Z0-9_.-]+)/playlists|iframe/playlist/([a-zA-Z0-9_.-]+))/(\d{1,12})/?", source.path)
        if not match:
            raise ValueError("Invalid Yandex Music playlist")
        path = f"/users/{match[1] or match[2]}/playlists/{match[3]}"
    data = json.loads(playlist_page(api + path + "?resumeStream=false&richTracks=true"))
    info = data.get("result", data)
    entries = info.get("tracks") or []
    rows = []
    for entry in entries[:1000]:
        item = entry.get("track") or entry
        artist = ", ".join(a["name"] for a in item.get("artists", []) if a.get("name"))
        if artist and item.get("title") and item.get("id"):
            title = item["title"]
            if item.get("version"):
                title += " (" + item["version"] + ")"
            rows.append(dict(id=str(item["id"]), title=title, artist=artist, duration_ms=item.get("durationMs")))
    return dict(provider="Yandex Music", title=info.get("title"), tracks=rows,
                limited=(info.get("trackCount") or len(entries)) > len(entries[:1000]))


def playlist(link):
    source = urlparse(link)
    if source.scheme != "https" or source.username or source.password:
        raise ValueError("Invalid playlist URL")
    if source.hostname == "open.spotify.com":
        return spotify_playlist(source)
    if source.hostname in ("music.yandex.ru", "music.yandex.com", "music.yandex.kz", "music.yandex.by"):
        return yandex_playlist(source)
    if source.hostname in ("deezer.com", "www.deezer.com"):
        match = re.fullmatch(r"/(?:[a-z]{2}/)?playlist/(\d{1,20})/?", source.path)
        if not match:
            raise ValueError("Invalid Deezer playlist")
        endpoint = "https://api.deezer.com/playlist/" + match[1]

        def fetch(path):
            with urlopen(path, timeout=10) as response:
                data = json.load(response)
            if "error" in data:
                raise ValueError("Deezer playlist unavailable")
            return data

        info = fetch(endpoint)
        entries = []
        for offset in range(0, min(info["nb_tracks"], 1000), 100):
            page = fetch(f"{endpoint}/tracks?index={offset}&limit=100")
            entries.extend(page["data"])
            if not page.get("next"):
                break
        rows = [dict(id=str(item["id"]), title=item["title"], artist=item["artist"]["name"],
                     duration=item.get("duration") or 0, artwork=item.get("album", {}).get("cover_medium", ""))
                for item in entries if item.get("id") and item.get("title")]
        return dict(provider="Deezer", title=info["title"], tracks=rows, limited=info["nb_tracks"] > 1000)

    playlist_id = parse_qs(source.query).get("list", [""])[0]
    if source.hostname not in ("youtube.com", "www.youtube.com", "music.youtube.com", "m.youtube.com", "youtu.be") or not re.fullmatch(r"[A-Za-z0-9_-]{10,100}", playlist_id):
        raise ValueError("Invalid YouTube playlist")
    from yt_dlp import YoutubeDL
    with YoutubeDL(dict(quiet=True, no_warnings=True, extract_flat=True, playlistend=1001,
                        skip_download=True, socket_timeout=12, retries=1, cachedir=False)) as client:
        info = client.extract_info("https://www.youtube.com/playlist?list=" + playlist_id, download=False)
    entries = info.get("entries") or []
    rows = [dict(id=item["id"], title=item["title"], artist=item.get("channel") or item.get("uploader") or "",
                 duration=item.get("duration") or 0)
            for item in entries[:1000] if item and item.get("title") and item.get("availability") not in
            ("private", "needs_auth", "subscriber_only", "premium_only") and
            re.fullmatch(r"[A-Za-z0-9_-]{11}", item.get("id") or "")]
    return dict(provider="YouTube", title=info.get("title") or "", tracks=rows, limited=len(entries) > 1000)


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
    if isinstance(exc, HTTPError):
        return "region" if exc.code == 451 else "source" if exc.code in (401, 403, 404) else "network"
    if isinstance(exc, URLError):
        return "network"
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
        mode = sys.argv[1]
        commands = {"resolve": resolve, "search": search, "playlist": playlist}
        result = commands[mode](data.decode("utf8")) if mode in commands else asyncio.run(identify(data))
    except Exception as exc:
        result = {"error": failure(exc)}
    print(json.dumps(result, ensure_ascii=True), flush=True)
