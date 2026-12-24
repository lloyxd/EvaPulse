import { useEffect, useState, type CSSProperties } from "react";
import { getDeviceStatus, setDeviceHost, updatePlayback } from "../api";
import type { DeviceStatus, PageId } from "../types";

interface HomePageProps {
  onNavigate: (page: PageId) => void;
}

function connectionLabel(status: DeviceStatus | null): string {
  if (!status?.connected) return "Offline";
  if (status.transport === "ble") return "Bluetooth";
  return "Connected · Wi-Fi";
}

export default function HomePage({ onNavigate }: HomePageProps) {
  const [status, setStatus] = useState<DeviceStatus | null>(null);
  const [hostOpen, setHostOpen] = useState(false);
  const [hostDraft, setHostDraft] = useState("evapulse.local");
  const [error, setError] = useState<string | null>(null);

  async function refresh() {
    try {
      const next = await getDeviceStatus();
      setStatus(next);
      setHostDraft(next.host.replace(/^https?:\/\//, ""));
      setError(null);
    } catch {
      setStatus(null);
    }
  }

  useEffect(() => {
    void refresh();
    const timer = window.setInterval(() => void refresh(), 4000);
    return () => window.clearInterval(timer);
  }, []);

  const playing = status?.playing;
  const volume = playing?.muted ? 0 : (playing?.volume ?? 62);
  const screenKind = playing?.screenKind === "image" ? "Image" : playing?.screenKind === "video" ? "Video" : "Nothing playing";
  const speakerText = playing?.muted
    ? "Muted"
    : playing?.synced && playing.screenFile
      ? playing.paused
        ? "Paused with video"
        : "Playing with video"
      : playing?.speakerTitle || playing?.speakerStatus || "Muted";

  async function patch(next: Parameters<typeof updatePlayback>[0]) {
    try {
      setStatus(await updatePlayback(next));
      setError(null);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not update playback.");
    }
  }

  async function saveHost() {
    try {
      const next = await setDeviceHost(hostDraft.trim() || "evapulse.local");
      setStatus(next);
      setHostOpen(false);
      setError(null);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not reach that address.");
    }
  }

  return (
    <>
      <header className="header">
        <div className="brand">EvaPulse</div>
        <div className="header-actions">
          <div className="conn-wrap">
            <button
              className={`conn${status?.connected ? "" : " offline"}`}
              type="button"
              onClick={() => setHostOpen((open) => !open)}
            >
              <span className="dot" />
              {connectionLabel(status)}
            </button>
            {hostOpen && (
              <div className="popover">
                <label htmlFor="hostInput">Wi-Fi address</label>
                <input
                  id="hostInput"
                  value={hostDraft}
                  onChange={(event) => setHostDraft(event.target.value)}
                  placeholder="evapulse.local"
                />
                <button className="cta" type="button" onClick={() => void saveHost()}>
                  Save
                </button>
              </div>
            )}
          </div>
          <button className="cta" type="button" onClick={() => onNavigate("send")}>
            + Send Media
          </button>
        </div>
      </header>

      <section className="cards">
        <article className="card">
          <span className="tag screen">Screen</span>
          <div className="preview">
            {playing?.screenFile ? (
              <div className="preview-empty">{playing.screenTitle}</div>
            ) : (
              <div className="preview-empty">Nothing playing</div>
            )}
          </div>
          <h2 className="title">{playing?.screenTitle || "Nothing playing"}</h2>
          <p className="subtitle">{screenKind}</p>
          <button className="card-btn" type="button" onClick={() => onNavigate("library")}>
            Change Screen
          </button>
        </article>

        <article className="card">
          <span className="tag speaker">Speaker</span>
          <div className="speaker-body">
            <p className="status">{speakerText}</p>
            <div className="vol-label">Volume</div>
            <input
              type="range"
              min={0}
              max={100}
              value={volume}
              aria-label="Volume"
              style={{ "--vol": `${volume}%` } as CSSProperties}
              onChange={(event) => {
                const next = Number(event.target.value);
                void patch({ volume: next, muted: next === 0 });
              }}
            />
            <div className="controls">
              <button className="ctrl" type="button" onClick={() => void patch({ paused: !playing?.paused })}>
                {playing?.paused ? "Play" : "Pause"}
              </button>
              <button className="ctrl" type="button" onClick={() => void patch({ muted: !playing?.muted })}>
                {playing?.muted ? "Unmute" : "Mute"}
              </button>
            </div>
          </div>
          <button className="card-btn" type="button" onClick={() => onNavigate("library")}>
            Change Sound
          </button>
        </article>
      </section>

      <div className="mode-row">
        <div className="mode-pill" role="group" aria-label="Playback pairing">
          <button
            type="button"
            className={playing?.synced !== false ? "on" : ""}
            onClick={() => void patch({ synced: true })}
          >
            Synced (Video + Sound)
          </button>
          <button
            type="button"
            className={playing?.synced === false ? "on sep" : ""}
            onClick={() => void patch({ synced: false })}
          >
            Separate (Screen + Sound)
          </button>
        </div>
      </div>
      {error && <p className="error-note">{error}</p>}
    </>
  );
}
