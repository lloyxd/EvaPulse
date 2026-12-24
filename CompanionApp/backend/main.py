"""FastAPI companion server: device bridge, staging, transfer, and logs."""

from __future__ import annotations

import asyncio
import json
import shutil
import time
import uuid
from pathlib import Path
from typing import Any

from fastapi import FastAPI, File, Form, HTTPException, Query, UploadFile
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import FileResponse, JSONResponse, StreamingResponse
from fastapi.staticfiles import StaticFiles

try:
    from . import log_store, media_processor
    from .esp32_bridge import DEFAULT_WIFI_HOST, DeviceOfflineError, Esp32Bridge
    from .models import (
        DeviceStatus,
        HostRequest,
        ModeRequest,
        PlaybackRequest,
        PlaybackState,
        PrepareRequest,
        TransferStartRequest,
        WifiConfigRequest,
    )
except ImportError:
    import log_store
    import media_processor
    from esp32_bridge import DEFAULT_WIFI_HOST, DeviceOfflineError, Esp32Bridge
    from models import (
        DeviceStatus,
        HostRequest,
        ModeRequest,
        PlaybackRequest,
        PlaybackState,
        PrepareRequest,
        TransferStartRequest,
        WifiConfigRequest,
    )

BACKEND_DIR = Path(__file__).resolve().parent
COMPANION_DIR = BACKEND_DIR.parent
DATA_DIR = COMPANION_DIR / "data"
STAGING_DIR = DATA_DIR / "staging"
FRONTEND_DIST = COMPANION_DIR / "frontend" / "dist"
FS_SAFETY_MARGIN = 16384
OFFLINE_USABLE_BYTES = 800 * 1024
DEFAULT_SCREEN_W = 128
DEFAULT_SCREEN_H = 128

DATA_DIR.mkdir(parents=True, exist_ok=True)
STAGING_DIR.mkdir(parents=True, exist_ok=True)

bridge = Esp32Bridge(DEFAULT_WIFI_HOST)
playback = PlaybackState()
jobs: dict[str, dict[str, Any]] = {}
transfers: dict[str, dict[str, Any]] = {}
_status_cache: dict[str, Any] = {"ts": 0.0, "payload": None}

app = FastAPI(title="EvaPulse Companion", version="1.0.0")
app.add_middleware(
    CORSMiddleware,
    allow_origins=[
        "http://localhost:5173",
        "http://127.0.0.1:5173",
    ],
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)


def _pretty_title(name: str | None) -> str | None:
    if not name:
        return None
    stem = Path(name).stem.replace("_", " ").replace("-", " ")
    return " ".join(part.capitalize() for part in stem.split()) or stem


def _screen_kind(name: str | None) -> str | None:
    if not name:
        return None
    lower = name.lower()
    if lower.endswith(".jpg") or lower.endswith(".jpeg"):
        return "image"
    if lower.endswith(".evav"):
        return "video"
    return None


def _speaker_status() -> str:
    if playback.muted:
        return "Muted"
    if playback.paused:
        return "Paused"
    if playback.synced and playback.screen_file and playback.speaker_file:
        return "Playing with video"
    if playback.speaker_file:
        return _pretty_title(playback.speaker_file) or "Playing"
    return "Muted"


def _playing_payload() -> dict[str, Any]:
    screen_file = playback.screen_file
    speaker_file = playback.speaker_file
    return {
        "screenFile": screen_file,
        "screenKind": playback.screen_kind or _screen_kind(screen_file),
        "screenTitle": _pretty_title(screen_file),
        "speakerFile": speaker_file,
        "speakerKind": playback.speaker_kind or ("sound" if speaker_file else None),
        "speakerTitle": _pretty_title(speaker_file),
        "speakerStatus": _speaker_status(),
        "synced": bool(playback.synced),
        "volume": int(playback.volume),
        "paused": bool(playback.paused),
        "muted": bool(playback.muted),
        "screen": {
            "file": screen_file,
            "name": screen_file,
            "kind": playback.screen_kind or _screen_kind(screen_file),
            "title": _pretty_title(screen_file),
        },
        "speaker": {
            "file": speaker_file,
            "name": speaker_file,
            "kind": playback.speaker_kind or ("sound" if speaker_file else None),
            "title": _pretty_title(speaker_file),
            "status": _speaker_status(),
            "volume": int(playback.volume),
            "paused": bool(playback.paused),
            "muted": bool(playback.muted),
        },
    }


def _radio_payload(connected: bool, label: str, avg_kbps: float | None) -> dict[str, Any]:
    clean_avg = avg_kbps if (isinstance(avg_kbps, (int, float)) and avg_kbps > 0) else None
    return {"connected": connected, "label": label, "avgKbps": clean_avg}


def _stats() -> dict[str, Any]:
    try:
        return log_store.get_connection_stats()
    except Exception:
        return {"wifiAvgKbps": 0.0, "bleAvgKbps": 0.0}


def _usable_bytes(fs_free: int | None, connected: bool) -> int:
    if connected and fs_free is not None:
        return max(0, int(fs_free) - FS_SAFETY_MARGIN)
    return OFFLINE_USABLE_BYTES


def _job_dir(job_id: str) -> Path:
    return STAGING_DIR / job_id


def _read_job(job_id: str) -> dict[str, Any]:
    if job_id in jobs:
        return jobs[job_id]
    meta_path = _job_dir(job_id) / "job.json"
    if not meta_path.is_file():
        raise HTTPException(status_code=404, detail="Staging job not found")
    try:
        job = json.loads(meta_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise HTTPException(status_code=404, detail="Staging job not found") from exc
    jobs[job_id] = job
    return job


def _write_job(job: dict[str, Any]) -> None:
    job_id = job["jobId"]
    jobs[job_id] = job
    path = _job_dir(job_id)
    path.mkdir(parents=True, exist_ok=True)
    (path / "job.json").write_text(json.dumps(job, indent=2), encoding="utf-8")


async def _save_upload(upload: UploadFile, dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    with dest.open("wb") as handle:
        while True:
            chunk = await upload.read(1024 * 1024)
            if not chunk:
                break
            handle.write(chunk)


def _group_files(raw_files: list[dict[str, Any]]) -> list[dict[str, Any]]:
    by_name = {str(item.get("name")): item for item in raw_files if item.get("name")}
    used: set[str] = set()
    grouped: list[dict[str, Any]] = []

    for name, item in sorted(by_name.items()):
        lower = name.lower()
        if not lower.endswith(".evav"):
            continue
        stem = Path(name).stem
        mp3_name = f"{stem}.mp3"
        screen_file = name
        speaker_file = mp3_name if mp3_name in by_name else None
        kind = "video_sound" if speaker_file else "video"
        used.add(name)
        if speaker_file:
            used.add(speaker_file)
        grouped.append(
            {
                "id": stem,
                "title": _pretty_title(stem) or stem,
                "kind": kind,
                "name": screen_file,
                "screenFile": screen_file,
                "speakerFile": speaker_file,
                "size": int(item.get("size") or 0)
                + (int(by_name[speaker_file].get("size") or 0) if speaker_file else 0),
                "onScreen": playback.screen_file == screen_file,
                "onSpeaker": bool(speaker_file and playback.speaker_file == speaker_file),
            }
        )

    for name, item in sorted(by_name.items()):
        if name in used:
            continue
        lower = name.lower()
        if lower.endswith(".jpg") or lower.endswith(".jpeg"):
            kind = "image"
            screen_file = name
            speaker_file = None
        elif lower.endswith(".mp3"):
            kind = "sound"
            screen_file = None
            speaker_file = name
        elif lower.endswith(".evav"):
            kind = "video"
            screen_file = name
            speaker_file = None
        else:
            continue
        grouped.append(
            {
                "id": name,
                "title": _pretty_title(name) or name,
                "kind": kind,
                "name": name,
                "screenFile": screen_file,
                "speakerFile": speaker_file,
                "size": int(item.get("size") or 0),
                "onScreen": bool(screen_file and playback.screen_file == screen_file),
                "onSpeaker": bool(speaker_file and playback.speaker_file == speaker_file),
            }
        )
    return grouped


async def _probe_device(force: bool = False) -> dict[str, Any]:
    now = time.monotonic()
    cached = _status_cache.get("payload")
    if not force and cached and (now - float(_status_cache.get("ts") or 0)) < 2.0:
        return cached

    stats = _stats()
    wifi_avg = stats.get("wifiAvgKbps")
    ble_avg = stats.get("bleAvgKbps")
    payload: dict[str, Any] = {
        "connected": False,
        "transport": None,
        "host": bridge.host,
        "device": None,
        "board": None,
        "chip": None,
        "mode": None,
        "screenW": bridge.last_screen_w or DEFAULT_SCREEN_W,
        "screenH": bridge.last_screen_h or DEFAULT_SCREEN_H,
        "fsTotal": 0,
        "fsUsed": 0,
        "fsFree": 0,
        "ip": None,
        "staConnected": False,
        "playing": _playing_payload(),
        "error": None,
        "wifi": _radio_payload(False, f"http://{bridge.host}", wifi_avg),
        "ble": _radio_payload(False, "EvaPulse-Sync", ble_avg),
    }

    info = await asyncio.to_thread(bridge.safe_get_info)
    if info:
        fs_total = int(info.get("fs_total") or 0)
        fs_used = int(info.get("fs_used") or 0)
        fs_free = int(info.get("fs_free") or max(0, fs_total - fs_used))
        screen_name = info.get("playing") or playback.screen_file
        if screen_name:
            playback.screen_file = str(screen_name)
            playback.screen_kind = _screen_kind(str(screen_name))
        payload.update(
            {
                "connected": True,
                "transport": "wifi",
                "device": info.get("device"),
                "board": info.get("board"),
                "chip": info.get("chip"),
                "mode": info.get("mode") or "wifi",
                "screenW": int(info.get("screen_w") or bridge.last_screen_w),
                "screenH": int(info.get("screen_h") or bridge.last_screen_h),
                "fsTotal": fs_total,
                "fsUsed": fs_used,
                "fsFree": fs_free,
                "ip": info.get("ip") or info.get("sta_ip"),
                "staConnected": bool(info.get("sta_connected")),
                "playing": _playing_payload(),
                "wifi": _radio_payload(True, f"http://{bridge.host}", wifi_avg),
            }
        )
        _status_cache["ts"] = now
        _status_cache["payload"] = payload
        return payload

    try:
        ble_info = await bridge.ble_get_info(scan_timeout=3.0)
        fs_free = int(ble_info.get("fs_free") or 0)
        fs_total = int(ble_info.get("fs_total") or 0)
        payload.update(
            {
                "connected": True,
                "transport": "ble",
                "device": ble_info.get("device") or "EvaPulse-Sync",
                "mode": "ble",
                "screenW": bridge.last_screen_w,
                "screenH": bridge.last_screen_h,
                "fsTotal": fs_total,
                "fsUsed": int(ble_info.get("fs_used") or max(0, fs_total - fs_free)),
                "fsFree": fs_free,
                "playing": _playing_payload(),
                "ble": _radio_payload(True, "EvaPulse-Sync", ble_avg),
            }
        )
    except Exception as exc:
        payload["error"] = str(exc) if not isinstance(exc, DeviceOfflineError) else None

    payload["playing"] = _playing_payload()
    _status_cache["ts"] = now
    _status_cache["payload"] = payload
    return payload


async def _current_transport() -> str | None:
    status = await _probe_device()
    return status.get("transport") if status.get("connected") else None


async def _list_device_files() -> list[dict[str, Any]]:
    transport = await _current_transport()
    if transport == "wifi":
        return await asyncio.to_thread(bridge.safe_list_files)
    if transport == "ble":
        try:
            return await bridge.ble_list_files()
        except Exception:
            return []
    wifi_files = await asyncio.to_thread(bridge.safe_list_files)
    if wifi_files:
        return wifi_files
    try:
        return await bridge.ble_list_files()
    except Exception:
        return []


async def _play_on_device(name: str) -> None:
    if not name:
        return
    lower = name.lower()
    if not (lower.endswith(".evav") or lower.endswith(".jpg") or lower.endswith(".jpeg")):
        return
    transport = await _current_transport()
    try:
        if transport == "ble":
            await bridge.ble_play_file(name)
        else:
            await asyncio.to_thread(bridge.play_file, name)
    except Exception:
        return


def _status_response(payload: dict[str, Any]) -> dict[str, Any]:
    model = DeviceStatus.model_validate(payload)
    data = model.model_dump(by_alias=True)
    data["playing"] = payload.get("playing") or data.get("playing")
    data["wifi"] = payload.get("wifi")
    data["ble"] = payload.get("ble")
    data["host"] = payload.get("host") or bridge.host
    return data


def _emit(transfer: dict[str, Any], event: dict[str, Any]) -> None:
    transfer["last"] = event
    queue: asyncio.Queue = transfer["queue"]
    try:
        queue.put_nowait(event)
    except asyncio.QueueFull:
        try:
            queue.get_nowait()
        except asyncio.QueueEmpty:
            pass
        queue.put_nowait(event)


def _log_transfer(**kwargs: Any) -> None:
    try:
        log_store.add_log(**kwargs)
    except Exception:
        pass


async def _run_transfer(transfer_id: str) -> None:
    transfer = transfers[transfer_id]
    job_id = transfer["jobId"]
    transport = transfer["transport"]
    started = time.perf_counter()
    title = "Transfer"
    total_bytes = 0
    sha_parts: list[str] = []
    try:
        job = _read_job(job_id)
        title = job.get("title") or job_id
        prepared = job.get("prepared") or {}
        files: list[tuple[str, Path]] = []
        speaker = prepared.get("speakerPath")
        screen = prepared.get("screenPath")
        if speaker:
            files.append((prepared.get("speakerName") or Path(speaker).name, Path(speaker)))
        if screen:
            files.append((prepared.get("screenName") or Path(screen).name, Path(screen)))
        if not files:
            raise RuntimeError("Nothing prepared to send. Run prepare first.")

        _emit(
            transfer,
            {
                "percent": 4,
                "status": "checking",
                "message": "Checking EvaPulse storage…",
                "done": False,
                "ok": False,
                "error": None,
            },
        )

        if transfer.get("clearFirst"):
            if transport == "ble":
                await bridge.ble_clear_all()
            else:
                await asyncio.to_thread(bridge.clear_all)

        payloads: list[tuple[str, bytes]] = []
        for name, path in files:
            if not path.is_file():
                raise RuntimeError(f"Prepared file missing: {path.name}")
            data = path.read_bytes()
            payloads.append((name, data))
            total_bytes += len(data)

        status = await _probe_device(force=True)
        usable = _usable_bytes(status.get("fsFree"), bool(status.get("connected")))
        if total_bytes > usable:
            raise RuntimeError(
                f"This send needs {total_bytes} bytes. Only {usable} bytes are free after the 16 KB safety margin."
            )

        uploaded = 0
        for index, (name, data) in enumerate(payloads):
            base = 10 + int((uploaded / max(total_bytes, 1)) * 80)

            def on_progress(percent: float, kbps: float, *, _name=name, _base=base, _size=len(data)) -> None:
                overall = _base + (percent / 100.0) * (80.0 * _size / max(total_bytes, 1))
                _emit(
                    transfer,
                    {
                        "percent": round(min(95.0, overall), 1),
                        "status": "sending",
                        "message": f"Sending {_name} · {kbps:.1f} KB/s",
                        "done": False,
                        "ok": False,
                        "error": None,
                        "kbps": kbps,
                    },
                )

            if transport == "ble":
                result = await bridge.ble_upload_file(name, data, on_progress=on_progress)
            else:
                result = await asyncio.to_thread(bridge.upload_file, name, data, on_progress)
            sha_parts.append(str(result.get("sha256") or ""))
            uploaded += len(data)
            _emit(
                transfer,
                {
                    "percent": round(10 + (uploaded / max(total_bytes, 1)) * 80, 1),
                    "status": "sending",
                    "message": f"Verified {name}",
                    "done": False,
                    "ok": False,
                    "error": None,
                },
            )

        screen_name = prepared.get("screenName")
        speaker_name = prepared.get("speakerName")
        if screen_name:
            playback.screen_file = screen_name
            playback.screen_kind = _screen_kind(screen_name)
            await _play_on_device(screen_name)
        if speaker_name:
            playback.speaker_file = speaker_name
            playback.speaker_kind = "sound"
        if screen_name and speaker_name and Path(screen_name).stem == Path(speaker_name).stem:
            playback.synced = True
        elif speaker_name and not screen_name:
            playback.synced = False
        playback.paused = False
        playback.muted = False if speaker_name else playback.muted
        _status_cache["payload"] = None

        elapsed_ms = int((time.perf_counter() - started) * 1000)
        kbps = (total_bytes / 1024.0) / max(elapsed_ms / 1000.0, 0.001)
        _log_transfer(
            title=title,
            filename=screen_name or speaker_name,
            size_bytes=total_bytes,
            transport=transport,
            status="success",
            kbps=round(kbps, 2),
            duration_ms=elapsed_ms,
            sha256=sha_parts[-1] if sha_parts else None,
            note="Sent & playing on EvaPulse",
        )
        done_event = {
            "percent": 100,
            "status": "done",
            "message": "Sent & playing on EvaPulse!",
            "done": True,
            "ok": True,
            "error": None,
        }
        transfer["done"] = True
        transfer["ok"] = True
        _emit(transfer, done_event)
    except Exception as exc:
        elapsed_ms = int((time.perf_counter() - started) * 1000)
        message = str(exc) or "Transfer failed"
        _log_transfer(
            title=title,
            filename=None,
            size_bytes=total_bytes,
            transport=transport,
            status="failed",
            duration_ms=elapsed_ms,
            note=message,
        )
        fail_event = {
            "percent": transfer.get("last", {}).get("percent", 0),
            "status": "failed",
            "message": message,
            "done": True,
            "ok": False,
            "error": message,
        }
        transfer["done"] = True
        transfer["ok"] = False
        _emit(transfer, fail_event)


@app.get("/api/device/status")
async def device_status() -> dict[str, Any]:
    payload = await _probe_device()
    return _status_response(payload)


@app.post("/api/device/host")
async def set_device_host(body: HostRequest) -> dict[str, Any]:
    bridge.set_host(body.host)
    _status_cache["payload"] = None
    payload = await _probe_device(force=True)
    return _status_response(payload)


@app.post("/api/device/playback")
async def update_playback(body: dict[str, Any]) -> dict[str, Any]:
    req = PlaybackRequest.model_validate(body)
    extra_play = body.get("play") or req.action
    if req.screen_file is not None:
        playback.screen_file = req.screen_file or None
        playback.screen_kind = _screen_kind(playback.screen_file)
    if req.speaker_file is not None:
        playback.speaker_file = req.speaker_file or None
        playback.speaker_kind = "sound" if playback.speaker_file else None
    if req.synced is not None:
        playback.synced = bool(req.synced)
        if playback.synced and playback.screen_file and not playback.speaker_file:
            playback.speaker_file = f"{Path(playback.screen_file).stem}.mp3"
            playback.speaker_kind = "sound"
    if req.volume is not None:
        playback.volume = max(0, min(100, int(req.volume)))
    if req.paused is not None:
        playback.paused = bool(req.paused)
    if req.muted is not None:
        playback.muted = bool(req.muted)

    play_target = None
    if extra_play in {"both", "screen", "synced"} or req.action in {"play", "both", "screen"}:
        play_target = playback.screen_file
        if extra_play == "both" and playback.screen_file:
            playback.speaker_file = playback.speaker_file or f"{Path(playback.screen_file).stem}.mp3"
            playback.synced = True
    elif extra_play == "speaker":
        play_target = None
    elif req.screen_file:
        play_target = playback.screen_file

    if play_target and not playback.paused:
        await _play_on_device(play_target)

    _status_cache["payload"] = None
    payload = await _probe_device(force=True)
    return _status_response(payload)


@app.get("/api/device/files")
async def device_files() -> dict[str, Any]:
    raw = await _list_device_files()
    grouped = _group_files(raw)
    return {"files": grouped, "items": grouped}


@app.delete("/api/device/files")
async def delete_device_files(
    name: str | None = Query(default=None),
    all: int | None = Query(default=None),
) -> dict[str, Any]:
    transport = await _current_transport()
    try:
        if all == 1:
            if transport == "ble":
                await bridge.ble_clear_all()
            else:
                await asyncio.to_thread(bridge.clear_all)
            playback.screen_file = None
            playback.screen_kind = None
            playback.speaker_file = None
            playback.speaker_kind = None
            playback.synced = False
            _status_cache["payload"] = None
            return {"ok": True, "cleared": True}
        if not name:
            raise HTTPException(status_code=400, detail="Provide name or all=1")
        if transport == "ble":
            await bridge.ble_delete_file(name)
        else:
            await asyncio.to_thread(bridge.delete_file, name)
        if playback.screen_file == name:
            playback.screen_file = None
            playback.screen_kind = None
        if playback.speaker_file == name:
            playback.speaker_file = None
            playback.speaker_kind = None
        _status_cache["payload"] = None
        return {"ok": True, "name": name}
    except HTTPException:
        raise
    except Exception as exc:
        raise HTTPException(status_code=503, detail=str(exc)) from exc


@app.post("/api/device/mode")
async def set_device_mode(body: ModeRequest) -> dict[str, Any]:
    mode = body.mode
    transport = await _current_transport()
    try:
        if mode == "wifi" and transport == "ble":
            reply = await bridge.ble_set_mode("wifi")
            result = {"ok": True, "mode": mode, "reply": reply, "rebooting": True}
        elif mode == "ble" and transport == "wifi":
            result = await asyncio.to_thread(bridge.set_mode, "ble")
        elif transport == "ble":
            reply = await bridge.ble_set_mode(mode)
            result = {"ok": True, "mode": mode, "reply": reply}
        else:
            result = await asyncio.to_thread(bridge.set_mode, mode)
    except Exception as exc:
        raise HTTPException(status_code=503, detail=str(exc)) from exc
    _status_cache["payload"] = None
    return result if isinstance(result, dict) else {"ok": True, "mode": mode}


@app.post("/api/device/wifi")
async def configure_device_wifi(body: WifiConfigRequest) -> dict[str, Any]:
    transport = await _current_transport()
    try:
        if transport == "ble":
            reply = await bridge.ble_configure_wifi(body.ssid, body.password)
            result = {"ok": True, "ssid": body.ssid, "reply": reply, "rebooting": True}
        else:
            result = await asyncio.to_thread(bridge.configure_wifi, body.ssid, body.password)
    except Exception as exc:
        raise HTTPException(status_code=503, detail=str(exc)) from exc
    _status_cache["payload"] = None
    return result if isinstance(result, dict) else {"ok": True, "ssid": body.ssid}


@app.post("/api/staging/upload")
async def staging_upload(
    mode: str = Form(...),
    visualFile: UploadFile | None = File(default=None),
    audioFile: UploadFile | None = File(default=None),
) -> dict[str, Any]:
    mode = (mode or "").strip().lower()
    if mode not in {"av", "video", "sound", "mix"}:
        raise HTTPException(status_code=400, detail="mode must be av, video, sound, or mix")
    if mode in {"av", "video", "mix"} and (visualFile is None or not visualFile.filename):
        raise HTTPException(status_code=400, detail="A visual file is required for this mode")
    if mode == "sound" and (audioFile is None or not audioFile.filename) and (
        visualFile is None or not visualFile.filename
    ):
        raise HTTPException(status_code=400, detail="An audio file is required for sound mode")

    job_id = uuid.uuid4().hex[:12]
    job_path = _job_dir(job_id)
    job_path.mkdir(parents=True, exist_ok=True)

    visual_path = None
    audio_path = None
    visual_info: dict[str, Any] | None = None
    audio_info: dict[str, Any] | None = None

    try:
        if visualFile is not None and visualFile.filename:
            visual_path = job_path / Path(visualFile.filename).name
            await _save_upload(visualFile, visual_path)
            visual_info = await asyncio.to_thread(media_processor.probe_media, str(visual_path))
        source_audio = audioFile if audioFile is not None and audioFile.filename else None
        if source_audio is None and mode == "sound" and visual_path is not None:
            audio_path = visual_path
            audio_info = visual_info
        elif source_audio is not None:
            audio_path = job_path / Path(source_audio.filename).name
            if visual_path is not None and audio_path == visual_path:
                audio_path = job_path / f"audio_{Path(source_audio.filename).name}"
            await _save_upload(source_audio, audio_path)
            audio_info = await asyncio.to_thread(media_processor.probe_media, str(audio_path))

        preview_src = visual_path or audio_path
        preview_path = job_path / "preview.jpg"
        if preview_src is not None:
            await asyncio.to_thread(media_processor.extract_preview_jpeg, str(preview_src), str(preview_path))

        title_src = (visualFile.filename if visualFile and visualFile.filename else None) or (
            audioFile.filename if audioFile and audioFile.filename else "Untitled"
        )
        has_visual = bool(visual_info and visual_info.get("kind") in {"video", "image"} and mode != "sound")
        visual_kind = visual_info.get("kind") if has_visual else None
        has_audio = bool(
            (audio_info and audio_info.get("hasAudio"))
            or (visual_info and visual_info.get("hasAudio") and mode in {"av", "mix"})
            or mode == "sound"
        )
        duration = 0.0
        width = None
        height = None
        if visual_info:
            duration = float(visual_info.get("durationSec") or 0.0)
            width = visual_info.get("width") or None
            height = visual_info.get("height") or None
        elif audio_info:
            duration = float(audio_info.get("durationSec") or 0.0)

        job = {
            "jobId": job_id,
            "mode": mode,
            "title": _pretty_title(title_src) or Path(str(title_src)).stem,
            "hasVisual": has_visual,
            "visualKind": visual_kind,
            "hasAudio": has_audio,
            "durationSec": duration,
            "sourceWidth": int(width) if width else None,
            "sourceHeight": int(height) if height else None,
            "previewUrl": f"/api/staging/{job_id}/preview",
            "visualPath": str(visual_path) if visual_path else None,
            "audioPath": str(audio_path) if audio_path else None,
            "previewPath": str(preview_path),
        }
        _write_job(job)
        return {
            "jobId": job_id,
            "mode": mode,
            "title": job["title"],
            "hasVisual": has_visual,
            "visualKind": visual_kind,
            "hasAudio": has_audio,
            "durationSec": duration,
            "sourceWidth": job["sourceWidth"],
            "sourceHeight": job["sourceHeight"],
            "previewUrl": job["previewUrl"],
        }
    except HTTPException:
        raise
    except Exception as exc:
        shutil.rmtree(job_path, ignore_errors=True)
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@app.get("/api/staging/{job_id}/preview")
async def staging_preview(job_id: str):
    job = _read_job(job_id)
    preview = Path(job.get("previewPath") or (_job_dir(job_id) / "preview.jpg"))
    if not preview.is_file():
        raise HTTPException(status_code=404, detail="Preview not found")
    return FileResponse(preview, media_type="image/jpeg")


@app.post("/api/staging/{job_id}/prepare")
async def staging_prepare(job_id: str, body: PrepareRequest) -> dict[str, Any]:
    job = _read_job(job_id)
    status = await _probe_device()
    width = int(body.width or status.get("screenW") or DEFAULT_SCREEN_W)
    height = int(body.height or status.get("screenH") or DEFAULT_SCREEN_H)
    usable = _usable_bytes(status.get("fsFree"), bool(status.get("connected")))
    usable_kb = max(32, usable // 1024)

    mode = job.get("mode") or "av"
    visual_path = job.get("visualPath")
    audio_path = job.get("audioPath")
    include_sound = bool(body.include_sound) and mode != "video"
    if mode == "sound":
        include_sound = True
    want_visual = bool(visual_path) and mode != "sound" and job.get("hasVisual")
    want_audio = include_sound and (bool(audio_path) or (mode in {"av", "mix"} and job.get("hasAudio")))

    out_dir = _job_dir(job_id) / "prepared"
    if out_dir.exists():
        shutil.rmtree(out_dir, ignore_errors=True)
    out_dir.mkdir(parents=True, exist_ok=True)

    screen_target = None
    speaker_target = None
    screen_name = None
    speaker_name = None
    screen_path = None
    speaker_path = None
    total_bytes = 0

    try:
        if want_visual and visual_path:
            visual_kind = job.get("visualKind") or "video"
            if visual_kind == "image":
                filename, path, size_bytes = await asyncio.to_thread(
                    media_processor.process_image,
                    visual_path,
                    str(out_dir),
                    width,
                    height,
                    body.fit_mode,
                    body.pan_x,
                    80,
                )
                screen_target = {
                    "kind": "image",
                    "name": filename,
                    "label": "Screen: Image",
                    "bytes": size_bytes,
                    "width": width,
                    "height": height,
                }
            else:
                video_budget = usable_kb if not want_audio else max(32, int(usable_kb * 0.7))
                filename, path, size_bytes, fps, frame_count, quality = await asyncio.to_thread(
                    media_processor.process_video_to_evav,
                    visual_path,
                    str(out_dir),
                    width,
                    height,
                    body.fit_mode,
                    body.pan_x,
                    body.trim_start,
                    body.trim_end,
                    body.quality_preset,
                    min(520, video_budget),
                )
                screen_target = {
                    "kind": "video",
                    "name": filename,
                    "label": "Screen: Video",
                    "bytes": size_bytes,
                    "fps": fps,
                    "frameCount": frame_count,
                    "quality": quality,
                    "width": width,
                    "height": height,
                }
            screen_name = filename
            screen_path = path
            total_bytes += int(size_bytes)

        if want_audio:
            source = audio_path or visual_path
            if not source:
                raise HTTPException(status_code=400, detail="No audio source available")
            remaining_kb = max(32, usable_kb - (total_bytes // 1024))
            filename, path, size_bytes, bitrate, sample_hz = await asyncio.to_thread(
                media_processor.process_audio_to_mp3,
                source,
                str(out_dir),
                body.trim_start,
                body.trim_end,
                body.quality_preset,
                min(280, remaining_kb),
            )
            speaker_name = filename
            speaker_path = path
            total_bytes += int(size_bytes)
            speaker_label = "Speaker: Synced Sound" if screen_name and Path(screen_name).stem == Path(filename).stem else "Speaker: Music"
            speaker_target = {
                "kind": "sound",
                "name": filename,
                "label": speaker_label,
                "bytes": size_bytes,
                "bitrateKbps": bitrate,
                "sampleHz": sample_hz,
            }
    except HTTPException:
        raise
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc

    fits = total_bytes <= usable and total_bytes > 0
    job["prepared"] = {
        "fitMode": body.fit_mode,
        "panX": body.pan_x,
        "trimStart": body.trim_start,
        "trimEnd": body.trim_end,
        "includeSound": include_sound,
        "qualityPreset": body.quality_preset,
        "screenName": screen_name,
        "screenPath": screen_path,
        "speakerName": speaker_name,
        "speakerPath": speaker_path,
        "totalBytes": total_bytes,
        "fitsDevice": fits,
        "usableBytes": usable,
    }
    _write_job(job)
    return {
        "jobId": job_id,
        "screenTarget": screen_target,
        "speakerTarget": speaker_target,
        "totalBytes": total_bytes,
        "fitsDevice": fits,
        "usableBytes": usable,
    }


@app.post("/api/transfer/start")
async def transfer_start(body: TransferStartRequest) -> dict[str, Any]:
    job = _read_job(body.job_id)
    if not job.get("prepared"):
        await staging_prepare(body.job_id, PrepareRequest())
        job = _read_job(body.job_id)
    transfer_id = uuid.uuid4().hex[:12]
    transfers[transfer_id] = {
        "id": transfer_id,
        "jobId": body.job_id,
        "transport": body.transport,
        "clearFirst": bool(body.clear_first),
        "queue": asyncio.Queue(maxsize=64),
        "last": {
            "percent": 0,
            "status": "queued",
            "message": "Transfer queued",
            "done": False,
            "ok": False,
            "error": None,
        },
        "done": False,
        "ok": False,
    }
    asyncio.create_task(_run_transfer(transfer_id))
    return {"transferId": transfer_id, "id": transfer_id, "jobId": body.job_id}


@app.get("/api/transfer/{transfer_id}/events")
async def transfer_events(transfer_id: str):
    transfer = transfers.get(transfer_id)
    if transfer is None:
        raise HTTPException(status_code=404, detail="Transfer not found")

    async def event_stream():
        last = transfer.get("last")
        if last:
            yield f"data: {json.dumps(last)}\n\n"
            if last.get("done"):
                return
        queue: asyncio.Queue = transfer["queue"]
        while True:
            try:
                event = await asyncio.wait_for(queue.get(), timeout=15.0)
            except asyncio.TimeoutError:
                yield "event: ping\ndata: {}\n\n"
                if transfer.get("done"):
                    break
                continue
            payload = json.dumps(event)
            yield f"data: {payload}\n\n"
            if event.get("done"):
                break

    return StreamingResponse(
        event_stream(),
        media_type="text/event-stream",
        headers={
            "Cache-Control": "no-cache",
            "Connection": "keep-alive",
            "X-Accel-Buffering": "no",
        },
    )


def _enrich_log(record: dict[str, Any]) -> dict[str, Any]:
    status = str(record.get("status") or "").lower()
    ok = status in {"success", "ok", "sent", "done", "verified"}
    duration_ms = record.get("durationMs", record.get("duration_ms"))
    size_bytes = record.get("sizeBytes", record.get("size_bytes", record.get("bytes")))
    return {
        **record,
        "ok": ok,
        "success": ok,
        "bytes": size_bytes,
        "size": size_bytes,
        "durationSec": (float(duration_ms) / 1000.0) if duration_ms else None,
        "detail": record.get("note") or record.get("detail"),
        "percent": 100 if ok else 40,
    }


@app.get("/api/logs")
async def list_logs(transport: str | None = Query(default=None)) -> dict[str, Any]:
    records = [_enrich_log(item) for item in reversed(log_store.get_logs(transport=transport))]
    stats = _stats()
    status = _status_cache.get("payload") or {}
    wifi_connected = bool((status.get("wifi") or {}).get("connected"))
    ble_connected = bool((status.get("ble") or {}).get("connected"))
    return {
        "logs": records,
        "stats": stats,
        "wifi": _radio_payload(wifi_connected, f"http://{bridge.host}", stats.get("wifiAvgKbps")),
        "ble": _radio_payload(ble_connected, "EvaPulse-Sync", stats.get("bleAvgKbps")),
    }


@app.delete("/api/logs")
async def delete_logs() -> dict[str, Any]:
    log_store.clear_logs()
    return {"ok": True}


@app.get("/api/health")
async def health() -> dict[str, str]:
    return {"ok": "true"}


if FRONTEND_DIST.is_dir():
    assets_dir = FRONTEND_DIST / "assets"
    if assets_dir.is_dir():
        app.mount("/assets", StaticFiles(directory=assets_dir), name="assets")

    @app.get("/{full_path:path}")
    async def spa_fallback(full_path: str):
        if full_path.startswith("api/"):
            return JSONResponse({"detail": "Not found"}, status_code=404)
        candidate = FRONTEND_DIST / full_path
        if full_path and candidate.is_file():
            return FileResponse(candidate)
        index = FRONTEND_DIST / "index.html"
        if index.is_file():
            return FileResponse(index)
        raise HTTPException(status_code=404, detail="Frontend build not found")
