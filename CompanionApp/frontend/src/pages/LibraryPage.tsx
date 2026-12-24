import { useEffect, useMemo, useState, type FormEvent } from "react";
import {
  clearDeviceFiles,
  deleteDeviceFile,
  getDeviceFiles,
  getDeviceStatus,
  saveDeviceWifi,
  setDeviceMode,
  updatePlayback,
} from "../api";
import type { DeviceStatus, LibraryFilter, LibraryItem, Transport } from "../types";

const FILTERS: { id: LibraryFilter; label: string }[] = [
  { id: "all", label: "All" },
  { id: "video", label: "Videos" },
  { id: "image", label: "Images" },
  { id: "sound", label: "Sounds" },
];

function kindLabel(kind: LibraryItem["kind"]): string {
  if (kind === "video_sound") return "Video + Sound";
  if (kind === "video") return "Video";
  if (kind === "image") return "Image";
  return "Sound";
}

function kindClass(kind: LibraryItem["kind"]): string {
  if (kind === "video_sound") return "lav";
  if (kind === "video") return "mint";
  if (kind === "image") return "sky";
  return "peach";
}

function matchesFilter(item: LibraryItem, filter: LibraryFilter): boolean {
  if (filter === "all") return true;
  if (filter === "video") return item.kind === "video" || item.kind === "video_sound";
  return item.kind === filter;
}

export default function LibraryPage() {
  const [items, setItems] = useState<LibraryItem[]>([]);
  const [status, setStatus] = useState<DeviceStatus | null>(null);
  const [filter, setFilter] = useState<LibraryFilter>("all");
  const [wifiOpen, setWifiOpen] = useState(false);
  const [ssid, setSsid] = useState("");
  const [password, setPassword] = useState("");
  const [error, setError] = useState<string | null>(null);

  async function refresh() {
    try {
      const [files, next] = await Promise.all([getDeviceFiles(), getDeviceStatus().catch(() => null)]);
      setItems(files);
      setStatus(next);
      setError(null);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not load saved media.");
    }
  }

  useEffect(() => {
    void refresh();
  }, []);

  const visible = useMemo(() => items.filter((item) => matchesFilter(item, filter)), [items, filter]);
  const mode: Transport = status?.transport === "ble" ? "ble" : "wifi";

  async function play(item: LibraryItem, playMode: "both" | "screen" | "speaker") {
    try {
      await updatePlayback(
        playMode === "both"
          ? {
              action: "both",
              screenFile: item.screenFile,
              speakerFile: item.speakerFile,
              synced: true,
            }
          : playMode === "screen"
            ? {
                action: "screen",
                screenFile: item.screenFile,
                synced: false,
              }
            : {
                action: "speaker",
                speakerFile: item.speakerFile,
                synced: false,
              },
      );
      await refresh();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not start playback.");
    }
  }

  async function remove(item: LibraryItem) {
    const name = item.screenFile || item.speakerFile;
    if (!name) return;
    try {
      await deleteDeviceFile(name);
      if (item.kind === "video_sound" && item.speakerFile && item.speakerFile !== name) {
        await deleteDeviceFile(item.speakerFile);
      }
      await refresh();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not delete that file.");
    }
  }

  async function changeMode(next: Transport) {
    try {
      await setDeviceMode(next);
      await refresh();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not switch connection.");
    }
  }

  async function saveWifi(event: FormEvent) {
    event.preventDefault();
    try {
      await saveDeviceWifi(ssid.trim(), password);
      setWifiOpen(false);
      setError(null);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not save Wi-Fi.");
    }
  }

  async function clearAll() {
    if (!window.confirm("Clear everything saved on EvaPulse?")) return;
    try {
      await clearDeviceFiles();
      await refresh();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not clear saved media.");
    }
  }

  return (
    <>
      <header className="topbar">
        <h1>Saved on EvaPulse</h1>
        <div className="filters" role="tablist" aria-label="Filter library">
          {FILTERS.map((item) => (
            <button
              key={item.id}
              type="button"
              className={`pill${filter === item.id ? " active" : ""}`}
              onClick={() => setFilter(item.id)}
            >
              {item.label}
            </button>
          ))}
        </div>
      </header>

      <section className="list" aria-label="Saved media">
        {visible.length === 0 && <p className="empty">Nothing in this filter.</p>}
        {visible.map((item) => (
          <article className="row" key={item.id}>
            <div className="meta">
              <span className="title">{item.title}</span>
              <span className={`kind ${kindClass(item.kind)}`}>{kindLabel(item.kind)}</span>
            </div>
            <div className="row-actions">
              {item.kind === "video_sound" && (
                <>
                  <button className="btn mint" type="button" onClick={() => void play(item, "both")}>
                    Play Both
                  </button>
                  <button className="btn ghost" type="button" onClick={() => void play(item, "screen")}>
                    Screen Only
                  </button>
                </>
              )}
              {(item.kind === "video" || item.kind === "image") && !item.onScreen && (
                <button className="btn ghost" type="button" onClick={() => void play(item, "screen")}>
                  Play on Screen
                </button>
              )}
              {item.kind === "sound" && !item.onSpeaker && (
                <button className="btn ghost" type="button" onClick={() => void play(item, "speaker")}>
                  Play on Speaker
                </button>
              )}
              {item.onScreen && <span className="live-tag sky">On Screen</span>}
              {item.onSpeaker && <span className="live-tag peach">On Speaker</span>}
              <button className="btn icon" type="button" aria-label={`Delete ${item.title}`} onClick={() => void remove(item)}>
                🗑
              </button>
            </div>
          </article>
        ))}
      </section>

      <section className="footer">
        <div className="footer-row">
          <div className="conn-line">
            <strong>Connection</strong>
            <div className="radio-toggle" role="group" aria-label="Connection">
              <button type="button" className={mode === "wifi" ? "active" : ""} onClick={() => void changeMode("wifi")}>
                Wi-Fi
              </button>
              <button type="button" className={mode === "ble" ? "active" : ""} onClick={() => void changeMode("ble")}>
                Bluetooth
              </button>
            </div>
          </div>
          <div className="header-tools">
            <button className="btn subtle" type="button" onClick={() => setWifiOpen((open) => !open)}>
              Wi-Fi Setup
            </button>
            <button className="btn subtle" type="button" onClick={() => void clearAll()}>
              Clear All
            </button>
          </div>
        </div>
        {wifiOpen && (
          <form className="wifi-form" onSubmit={(event) => void saveWifi(event)}>
            <label>
              SSID
              <input value={ssid} onChange={(event) => setSsid(event.target.value)} autoComplete="off" />
            </label>
            <label>
              Password
              <input type="password" value={password} onChange={(event) => setPassword(event.target.value)} autoComplete="off" />
            </label>
            <button type="submit" className="btn mint">
              Save
            </button>
          </form>
        )}
      </section>
      {error && <p className="error-note">{error}</p>}
    </>
  );
}
