export type PageId = "home" | "send" | "library" | "logs";

export type SendMode = "av" | "video" | "sound" | "mix";

export type Transport = "wifi" | "ble";

export type FitMode = "crop" | "letterbox";

export type QualityPreset = "auto" | "smoother" | "sharper";

export type PanChoice = "left" | "center" | "right";

export type LibraryKind = "video_sound" | "video" | "image" | "sound";

export type LibraryFilter = "all" | "video" | "image" | "sound";

export type LogFilter = "all" | "wifi" | "ble";

export interface PlayingState {
  screenTitle: string | null;
  screenKind: "video" | "image" | null;
  screenFile: string | null;
  speakerTitle: string | null;
  speakerStatus: string;
  speakerFile: string | null;
  synced: boolean;
  volume: number;
  paused: boolean;
  muted: boolean;
}

export interface RadioStatus {
  connected: boolean;
  label: string;
  avgKbps: number | null;
}

export interface DeviceStatus {
  connected: boolean;
  transport: Transport | null;
  host: string;
  screenW: number;
  screenH: number;
  playing: PlayingState;
  wifi: RadioStatus;
  ble: RadioStatus;
}

export interface LibraryItem {
  id: string;
  title: string;
  kind: LibraryKind;
  screenFile: string | null;
  speakerFile: string | null;
  onScreen: boolean;
  onSpeaker: boolean;
}

export interface StageUploadResponse {
  jobId: string;
  mode: SendMode;
  title: string;
  hasVisual: boolean;
  visualKind: "video" | "image" | null;
  hasAudio: boolean;
  durationSec: number | null;
  sourceWidth: number | null;
  sourceHeight: number | null;
  previewUrl: string | null;
}

export interface PrepareRequest {
  fitMode: FitMode;
  panX: number;
  trimStart: number;
  trimEnd: number | null;
  includeSound: boolean;
  qualityPreset: QualityPreset;
}

export interface MediaTarget {
  kind: string;
  name: string | null;
  label: string;
}

export interface PrepareResponse {
  screenTarget: MediaTarget | null;
  speakerTarget: MediaTarget | null;
  totalBytes: number;
  fitsDevice: boolean;
}

export interface TransferStartResponse {
  transferId: string;
}

export interface TransferEvent {
  percent: number;
  status: string;
  message: string | null;
  done: boolean;
  ok: boolean;
  error: string | null;
}

export interface TransferLog {
  id: string;
  title: string;
  transport: Transport;
  ok: boolean;
  timestamp: string;
  bytes: number | null;
  durationSec: number | null;
  kbps: number | null;
  detail: string;
  percent: number;
}

export interface LogsPayload {
  logs: TransferLog[];
  wifi: RadioStatus;
  ble: RadioStatus;
}

export interface PlaybackPatch {
  synced?: boolean;
  volume?: number;
  paused?: boolean;
  muted?: boolean;
  action?: "both" | "screen" | "speaker" | "play";
  screenFile?: string | null;
  speakerFile?: string | null;
}
