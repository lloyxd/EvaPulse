import type {
  DeviceStatus,
  LibraryItem,
  LibraryKind,
  LogsPayload,
  MediaTarget,
  PlayingState,
  PrepareRequest,
  PrepareResponse,
  RadioStatus,
  SendMode,
  StageUploadResponse,
  TransferEvent,
  TransferLog,
  TransferStartResponse,
  Transport,
  PlaybackPatch,
} from "./types";

const DEFAULT_HOST = "evapulse.local";

function asRecord(value: unknown): Record<string, unknown> {
  return value !== null && typeof value === "object" ? (value as Record<string, unknown>) : {};
}

function asString(value: unknown, fallback = ""): string {
  return typeof value === "string" ? value : fallback;
}

function asNumber(value: unknown, fallback = 0): number {
  return typeof value === "number" && Number.isFinite(value) ? value : fallback;
}

function asBool(value: unknown, fallback = false): boolean {
  return typeof value === "boolean" ? value : fallback;
}

function pick(obj: Record<string, unknown>, keys: string[]): unknown {
  for (const key of keys) {
    if (obj[key] !== undefined && obj[key] !== null) return obj[key];
  }
  return undefined;
}

async function readError(res: Response): Promise<string> {
  try {
    const data = asRecord(await res.json());
    const detail = pick(data, ["detail", "message", "error"]);
    if (typeof detail === "string" && detail.trim()) return detail;
  } catch {
    /* ignore parse errors */
  }
  return "Something went wrong. Please try again.";
}

async function request<T>(path: string, init?: RequestInit): Promise<T> {
  const res = await fetch(path, init);
  if (!res.ok) throw new Error(await readError(res));
  if (res.status === 204) return undefined as T;
  const text = await res.text();
  if (!text) return undefined as T;
  return JSON.parse(text) as T;
}

function prettyTitle(name: string | null): string | null {
  if (!name) return null;
  return name
    .replace(/\.[^.]+$/, "")
    .replace(/[_-]+/g, " ")
    .replace(/\b\w/g, (ch) => ch.toUpperCase());
}

function normalizePlaying(raw: unknown): PlayingState {
  const src = asRecord(raw);
  const screen = asRecord(pick(src, ["screen", "screenSlot"]));
  const speaker = asRecord(pick(src, ["speaker", "speakerSlot"]));
  const screenFile = asString(pick(src, ["screenFile", "playing"]) || pick(screen, ["file", "name"]), "") || null;
  const speakerFile = asString(pick(src, ["speakerFile"]) || pick(speaker, ["file", "name"]), "") || null;
  const screenKindRaw = asString(pick(src, ["screenKind"]) || pick(screen, ["kind"]), "");
  const screenKind =
    screenKindRaw === "video" || screenKindRaw === "image"
      ? screenKindRaw
      : screenFile?.endsWith(".jpg")
        ? "image"
        : screenFile
          ? "video"
          : null;
  const synced = asBool(pick(src, ["synced"]), Boolean(screenFile && speakerFile));
  const muted = asBool(pick(src, ["muted"]) ?? pick(speaker, ["muted"]));
  const paused = asBool(pick(src, ["paused"]) ?? pick(speaker, ["paused"]));
  const volume = Math.max(0, Math.min(100, asNumber(pick(src, ["volume"]) ?? pick(speaker, ["volume"]), 62)));
  const speakerTitle =
    asString(pick(src, ["speakerTitle"]) || pick(speaker, ["title"]), "") || prettyTitle(speakerFile);
  let speakerStatus = asString(pick(src, ["speakerStatus"]) || pick(speaker, ["status"]), "");
  if (!speakerStatus) {
    if (muted) speakerStatus = "Muted";
    else if (synced && screenFile) speakerStatus = paused ? "Paused with video" : "Playing with video";
    else if (speakerTitle) speakerStatus = speakerTitle;
    else speakerStatus = "Muted";
  }
  return {
    screenTitle: asString(pick(src, ["screenTitle"]) || pick(screen, ["title"]), "") || prettyTitle(screenFile),
    screenKind,
    screenFile,
    speakerTitle,
    speakerStatus,
    speakerFile,
    synced,
    volume,
    paused,
    muted,
  };
}

function normalizeRadio(raw: unknown, fallbackLabel: string, connected: boolean): RadioStatus {
  const src = asRecord(raw);
  const avg = pick(src, ["avgKbps", "avg_kbps", "kbps"]);
  return {
    connected: asBool(pick(src, ["connected"]), connected),
    label: asString(pick(src, ["label", "host", "name"]), fallbackLabel),
    avgKbps: typeof avg === "number" ? avg : null,
  };
}

export function normalizeStatus(raw: unknown): DeviceStatus {
  const src = asRecord(raw);
  const transportRaw = asString(pick(src, ["transport", "mode", "radio"]), "").toLowerCase();
  const connected = asBool(pick(src, ["connected", "online"]), transportRaw === "wifi" || transportRaw === "ble");
  const transport: Transport | null =
    transportRaw === "ble" || transportRaw === "bluetooth"
      ? "ble"
      : transportRaw === "wifi"
        ? "wifi"
        : connected
          ? "wifi"
          : null;
  const host = asString(pick(src, ["host", "ip"]), DEFAULT_HOST);
  return {
    connected,
    transport: connected ? transport : null,
    host,
    screenW: asNumber(pick(src, ["screenW", "screen_w"]), 128),
    screenH: asNumber(pick(src, ["screenH", "screen_h"]), 128),
    playing: normalizePlaying(pick(src, ["playing"]) ?? src),
    wifi: normalizeRadio(pick(src, ["wifi"]), host.startsWith("http") ? host : `http://${host}`, connected && transport === "wifi"),
    ble: normalizeRadio(pick(src, ["ble", "bluetooth"]), "EvaPulse-Sync", connected && transport === "ble"),
  };
}

function kindFromName(name: string): LibraryKind | null {
  const lower = name.toLowerCase();
  if (lower.endsWith(".evav")) return "video";
  if (lower.endsWith(".jpg") || lower.endsWith(".jpeg")) return "image";
  if (lower.endsWith(".mp3")) return "sound";
  return null;
}

function normalizeLibraryItem(raw: unknown, index: number): LibraryItem | null {
  if (typeof raw === "string") {
    const kind = kindFromName(raw);
    if (!kind) return null;
    return {
      id: raw,
      title: prettyTitle(raw) ?? raw,
      kind,
      screenFile: kind === "sound" ? null : raw,
      speakerFile: kind === "sound" ? raw : null,
      onScreen: false,
      onSpeaker: false,
    };
  }
  const src = asRecord(raw);
  const name = asString(pick(src, ["name", "file", "id"]), `item-${index}`);
  const kindRaw = asString(pick(src, ["kind", "type"]), "");
  const kind: LibraryKind =
    kindRaw === "video_sound" || kindRaw === "video" || kindRaw === "image" || kindRaw === "sound"
      ? kindRaw
      : kindFromName(name) ?? "video";
  return {
    id: asString(pick(src, ["id"]), name),
    title: asString(pick(src, ["title"]), prettyTitle(name) ?? name),
    kind,
    screenFile: asString(pick(src, ["screenFile", "screen"]), "") || (kind === "sound" ? null : name),
    speakerFile: asString(pick(src, ["speakerFile", "speaker"]), "") || (kind === "sound" || kind === "video_sound" ? name.replace(/\.[^.]+$/, ".mp3") : null),
    onScreen: asBool(pick(src, ["onScreen", "on_screen"])),
    onSpeaker: asBool(pick(src, ["onSpeaker", "on_speaker"])),
  };
}

export function normalizeFiles(raw: unknown): LibraryItem[] {
  const src = asRecord(raw);
  const list = Array.isArray(raw)
    ? raw
    : Array.isArray(src.files)
      ? src.files
      : Array.isArray(src.items)
        ? src.items
        : [];
  return list.map(normalizeLibraryItem).filter((item): item is LibraryItem => item !== null);
}

function normalizeTarget(raw: unknown, fallbackLabel: string): MediaTarget | null {
  if (!raw) return null;
  if (typeof raw === "string") return { kind: raw, name: raw, label: fallbackLabel };
  const src = asRecord(raw);
  const kind = asString(pick(src, ["kind", "type"]), "");
  const name = asString(pick(src, ["name", "file"]), "") || null;
  const label = asString(pick(src, ["label"]), fallbackLabel);
  if (!kind && !name) return null;
  return { kind: kind || "media", name, label };
}

export function normalizeStage(raw: unknown): StageUploadResponse {
  const src = asRecord(raw);
  const jobId = asString(pick(src, ["jobId", "job_id", "id"]));
  const modeRaw = asString(pick(src, ["mode"]), "av");
  const mode: SendMode = modeRaw === "video" || modeRaw === "sound" || modeRaw === "mix" ? modeRaw : "av";
  const visualKindRaw = asString(pick(src, ["visualKind", "visual_kind"]), "");
  return {
    jobId,
    mode,
    title: asString(pick(src, ["title"]), "Untitled"),
    hasVisual: asBool(pick(src, ["hasVisual", "has_visual"]), mode !== "sound"),
    visualKind: visualKindRaw === "image" ? "image" : visualKindRaw === "video" ? "video" : mode === "sound" ? null : "video",
    hasAudio: asBool(pick(src, ["hasAudio", "has_audio"]), mode !== "video"),
    durationSec: typeof pick(src, ["durationSec", "duration_sec", "duration"]) === "number"
      ? asNumber(pick(src, ["durationSec", "duration_sec", "duration"]))
      : null,
    sourceWidth: typeof pick(src, ["sourceWidth", "source_width", "width"]) === "number"
      ? asNumber(pick(src, ["sourceWidth", "source_width", "width"]))
      : null,
    sourceHeight: typeof pick(src, ["sourceHeight", "source_height", "height"]) === "number"
      ? asNumber(pick(src, ["sourceHeight", "source_height", "height"]))
      : null,
    previewUrl: asString(pick(src, ["previewUrl", "preview_url"]), jobId ? `/api/staging/${jobId}/preview` : "") || null,
  };
}

export function normalizePrepare(raw: unknown): PrepareResponse {
  const src = asRecord(raw);
  return {
    screenTarget: normalizeTarget(pick(src, ["screenTarget", "screen_target"]), "Screen"),
    speakerTarget: normalizeTarget(pick(src, ["speakerTarget", "speaker_target"]), "Speaker"),
    totalBytes: asNumber(pick(src, ["totalBytes", "total_bytes"]), 0),
    fitsDevice: asBool(pick(src, ["fitsDevice", "fits_device"]), true),
  };
}

export function normalizeTransferStart(raw: unknown): TransferStartResponse {
  const src = asRecord(raw);
  return { transferId: asString(pick(src, ["transferId", "transfer_id", "id"])) };
}

export function normalizeTransferEvent(raw: unknown): TransferEvent {
  const src = asRecord(raw);
  const percent = Math.max(0, Math.min(100, asNumber(pick(src, ["percent", "progress", "pct"]), 0)));
  const status = asString(pick(src, ["status", "state"]), "");
  const error = asString(pick(src, ["error", "detail"]), "") || null;
  const done = asBool(pick(src, ["done", "complete"]), status === "done" || status === "complete" || status === "failed" || percent >= 100);
  const ok = asBool(pick(src, ["ok", "success"]), done && !error && status !== "failed");
  return {
    percent: done && ok ? 100 : percent,
    status,
    message: asString(pick(src, ["message"]), "") || null,
    done,
    ok,
    error,
  };
}

function normalizeLog(raw: unknown, index: number): TransferLog {
  const src = asRecord(raw);
  const transportRaw = asString(pick(src, ["transport", "radio"]), "wifi").toLowerCase();
  const transport: Transport = transportRaw === "ble" || transportRaw === "bluetooth" ? "ble" : "wifi";
  const ok = asBool(pick(src, ["ok", "success"]), asString(pick(src, ["status"]), "sent") !== "failed");
  const kbps = pick(src, ["kbps", "speed"]);
  const bytes = pick(src, ["bytes", "size"]);
  const duration = pick(src, ["durationSec", "duration_sec", "seconds", "ms"]);
  const durationSec =
    typeof duration === "number" ? (asString(pick(src, ["ms"])) && duration > 1000 ? duration / 1000 : duration) : null;
  return {
    id: asString(pick(src, ["id"]), `log-${index}`),
    title: asString(pick(src, ["title", "name"]), "Transfer"),
    transport,
    ok,
    timestamp: asString(pick(src, ["timestamp", "time", "createdAt"]), ""),
    bytes: typeof bytes === "number" ? bytes : null,
    durationSec,
    kbps: typeof kbps === "number" ? kbps : null,
    detail: asString(pick(src, ["detail", "note", "message"]), ok ? "Sent to EvaPulse" : "Transfer failed"),
    percent: ok ? 100 : Math.max(8, Math.min(100, asNumber(pick(src, ["percent"]), 42))),
  };
}

export function normalizeLogs(raw: unknown, status?: DeviceStatus | null): LogsPayload {
  const src = asRecord(raw);
  const list = Array.isArray(raw) ? raw : Array.isArray(src.logs) ? src.logs : Array.isArray(src.items) ? src.items : [];
  const stats = asRecord(pick(src, ["stats", "connections"]));
  return {
    logs: list.map(normalizeLog),
    wifi: normalizeRadio(pick(src, ["wifi"]) ?? pick(stats, ["wifi"]), status?.wifi.label ?? `http://${DEFAULT_HOST}`, status?.wifi.connected ?? false),
    ble: normalizeRadio(pick(src, ["ble", "bluetooth"]) ?? pick(stats, ["ble"]), "EvaPulse-Sync", status?.ble.connected ?? false),
  };
}

export async function getDeviceStatus(): Promise<DeviceStatus> {
  return normalizeStatus(await request<unknown>("/api/device/status"));
}

export async function setDeviceHost(host: string): Promise<DeviceStatus> {
  return normalizeStatus(
    await request<unknown>("/api/device/host", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ host }),
    }),
  );
}

export async function updatePlayback(patch: PlaybackPatch): Promise<DeviceStatus> {
  return normalizeStatus(
    await request<unknown>("/api/device/playback", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(patch),
    }),
  );
}

export async function getDeviceFiles(): Promise<LibraryItem[]> {
  return normalizeFiles(await request<unknown>("/api/device/files"));
}

export async function deleteDeviceFile(name: string): Promise<void> {
  await request(`/api/device/files?name=${encodeURIComponent(name)}`, { method: "DELETE" });
}

export async function clearDeviceFiles(): Promise<void> {
  await request("/api/device/files?all=1", { method: "DELETE" });
}

export async function setDeviceMode(mode: Transport): Promise<void> {
  await request("/api/device/mode", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ mode }),
  });
}

export async function saveDeviceWifi(ssid: string, password: string): Promise<void> {
  await request("/api/device/wifi", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ ssid, password }),
  });
}

export async function uploadStaging(mode: SendMode, visualFile: File | null, audioFile: File | null): Promise<StageUploadResponse> {
  const body = new FormData();
  body.append("mode", mode);
  if (visualFile) body.append("visualFile", visualFile);
  if (audioFile) body.append("audioFile", audioFile);
  return normalizeStage(
    await request<unknown>("/api/staging/upload", {
      method: "POST",
      body,
    }),
  );
}

export async function prepareStaging(jobId: string, payload: PrepareRequest): Promise<PrepareResponse> {
  return normalizePrepare(
    await request<unknown>(`/api/staging/${encodeURIComponent(jobId)}/prepare`, {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(payload),
    }),
  );
}

export async function startTransfer(jobId: string, transport: Transport): Promise<TransferStartResponse> {
  return normalizeTransferStart(
    await request<unknown>("/api/transfer/start", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ jobId, transport }),
    }),
  );
}

export function subscribeTransfer(transferId: string, onEvent: (event: TransferEvent) => void, onError: (message: string) => void): () => void {
  const source = new EventSource(`/api/transfer/${encodeURIComponent(transferId)}/events`);
  const handle = (raw: MessageEvent<string>) => {
    try {
      onEvent(normalizeTransferEvent(JSON.parse(raw.data)));
    } catch {
      onEvent(normalizeTransferEvent({ message: raw.data }));
    }
  };
  source.onmessage = (raw) => {
    if (!raw.data || raw.data === "{}") return;
    handle(raw);
  };
  source.addEventListener("progress", handle as EventListener);
  source.addEventListener("done", handle as EventListener);
  source.addEventListener("ping", () => undefined);
  source.addEventListener("error", ((event: Event) => {
    if (event instanceof MessageEvent && typeof event.data === "string") {
      handle(event as MessageEvent<string>);
      return;
    }
    if (source.readyState === EventSource.CLOSED) onError("The transfer connection closed.");
  }) as EventListener);
  return () => source.close();
}

export async function getLogs(): Promise<LogsPayload> {
  const [logsRaw, status] = await Promise.all([
    request<unknown>("/api/logs"),
    getDeviceStatus().catch(() => null),
  ]);
  return normalizeLogs(logsRaw, status);
}

export async function clearLogs(): Promise<void> {
  await request("/api/logs", { method: "DELETE" });
}

export function panToX(pan: "left" | "center" | "right"): number {
  if (pan === "left") return -1;
  if (pan === "right") return 1;
  return 0;
}

export function formatClock(totalSec: number): string {
  const safe = Math.max(0, Math.floor(totalSec));
  const m = Math.floor(safe / 60);
  const s = safe % 60;
  return `${m}:${s.toString().padStart(2, "0")}`;
}

export function formatBytes(bytes: number | null): string {
  if (bytes == null) return "—";
  if (bytes < 1024) return `${bytes} B`;
  return `${(bytes / 1024).toFixed(bytes >= 10240 ? 0 : 1)} KB`;
}

export function formatTimeLabel(value: string): string {
  if (!value) return "";
  const date = new Date(value);
  if (Number.isNaN(date.getTime())) return value;
  return date.toLocaleTimeString([], { hour: "numeric", minute: "2-digit" });
}
