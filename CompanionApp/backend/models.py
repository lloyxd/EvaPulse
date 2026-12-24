"""Pydantic v2 request and response models for the EvaPulse companion API."""

from __future__ import annotations

from typing import Any, Literal

from pydantic import BaseModel, ConfigDict, Field


class CompanionModel(BaseModel):
    model_config = ConfigDict(populate_by_name=True, extra="ignore")


class PlaybackState(CompanionModel):
    screen_file: str | None = Field(default=None, alias="screenFile")
    screen_kind: str | None = Field(default=None, alias="screenKind")
    speaker_file: str | None = Field(default=None, alias="speakerFile")
    speaker_kind: str | None = Field(default=None, alias="speakerKind")
    synced: bool = False
    volume: int = 15
    paused: bool = False
    muted: bool = False


class DeviceStatus(CompanionModel):
    connected: bool = False
    transport: str | None = None
    host: str | None = None
    device: str | None = None
    board: str | None = None
    chip: str | None = None
    mode: str | None = None
    screen_w: int = Field(default=128, alias="screenW")
    screen_h: int = Field(default=128, alias="screenH")
    fs_total: int = Field(default=0, alias="fsTotal")
    fs_used: int = Field(default=0, alias="fsUsed")
    fs_free: int = Field(default=0, alias="fsFree")
    ip: str | None = None
    sta_connected: bool = Field(default=False, alias="staConnected")
    playing: PlaybackState = Field(default_factory=PlaybackState)
    error: str | None = None


class PlaybackRequest(CompanionModel):
    screen_file: str | None = Field(default=None, alias="screenFile")
    speaker_file: str | None = Field(default=None, alias="speakerFile")
    synced: bool | None = None
    volume: int | None = None
    paused: bool | None = None
    muted: bool | None = None
    action: str | None = None


class HostRequest(CompanionModel):
    host: str


class ModeRequest(CompanionModel):
    mode: Literal["wifi", "ble"]


class WifiConfigRequest(CompanionModel):
    ssid: str
    password: str = ""


class StageUploadResponse(CompanionModel):
    job_id: str = Field(alias="jobId")
    mode: str
    title: str
    has_visual: bool = Field(alias="hasVisual")
    visual_kind: str | None = Field(default=None, alias="visualKind")
    has_audio: bool = Field(alias="hasAudio")
    duration_sec: float = Field(default=0.0, alias="durationSec")
    source_width: int | None = Field(default=None, alias="sourceWidth")
    source_height: int | None = Field(default=None, alias="sourceHeight")
    preview_url: str | None = Field(default=None, alias="previewUrl")


class PrepareRequest(CompanionModel):
    fit_mode: str = Field(default="crop", alias="fitMode")
    pan_x: float = Field(default=0.0, alias="panX")
    trim_start: float = Field(default=0.0, alias="trimStart")
    trim_end: float | None = Field(default=None, alias="trimEnd")
    include_sound: bool = Field(default=True, alias="includeSound")
    quality_preset: str = Field(default="auto", alias="qualityPreset")
    width: int | None = None
    height: int | None = None


class PrepareResponse(CompanionModel):
    job_id: str = Field(alias="jobId")
    screen_target: dict[str, Any] | None = Field(default=None, alias="screenTarget")
    speaker_target: dict[str, Any] | None = Field(default=None, alias="speakerTarget")
    total_bytes: int = Field(default=0, alias="totalBytes")
    fits_device: bool = Field(default=False, alias="fitsDevice")
    usable_bytes: int | None = Field(default=None, alias="usableBytes")


class TransferStartRequest(CompanionModel):
    job_id: str = Field(alias="jobId")
    transport: Literal["wifi", "ble"]
    clear_first: bool = Field(default=False, alias="clearFirst")


class TransferLogEntry(CompanionModel):
    id: str
    timestamp: str
    title: str | None = None
    filename: str | None = None
    size_bytes: int = Field(default=0, alias="sizeBytes")
    transport: str
    status: str
    kbps: float | None = None
    duration_ms: int | None = Field(default=None, alias="durationMs")
    sha256: str | None = None
    note: str | None = None


class LogsResponse(CompanionModel):
    logs: list[TransferLogEntry] = Field(default_factory=list)
    stats: dict[str, Any] = Field(default_factory=dict)
