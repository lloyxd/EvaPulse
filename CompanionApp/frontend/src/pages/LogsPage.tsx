import { useEffect, useMemo, useState } from "react";
import { clearLogs, formatBytes, formatTimeLabel, getLogs } from "../api";
import type { LogFilter, LogsPayload, TransferLog } from "../types";

function statsLine(log: TransferLog): string {
  const size = formatBytes(log.bytes);
  if (!log.ok) return `${size} · Dropped`;
  const seconds = log.durationSec != null ? `${log.durationSec.toFixed(1)} s` : "—";
  const speed = log.kbps != null ? `${log.kbps.toFixed(1)} KB/s` : "—";
  return `${size} · ${seconds} · ${speed}`;
}

function avgLabel(value: number | null): string {
  return value == null ? "—" : `${value.toFixed(0)} KB/s`;
}

export default function LogsPage() {
  const [payload, setPayload] = useState<LogsPayload | null>(null);
  const [filter, setFilter] = useState<LogFilter>("all");
  const [openId, setOpenId] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);

  async function refresh() {
    try {
      setPayload(await getLogs());
      setError(null);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not load transfer logs.");
    }
  }

  useEffect(() => {
    void refresh();
  }, []);

  const visible = useMemo(() => {
    const logs = payload?.logs ?? [];
    if (filter === "all") return logs;
    return logs.filter((log) => log.transport === filter);
  }, [payload, filter]);

  async function onClear() {
    try {
      await clearLogs();
      setOpenId(null);
      await refresh();
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not clear logs.");
    }
  }

  const wifi = payload?.wifi;
  const ble = payload?.ble;

  return (
    <>
      <header className="topbar">
        <h1>Transfer Logs</h1>
        <div className="header-tools">
          <div className="filters" role="tablist" aria-label="Filter transfers">
            {(["all", "wifi", "ble"] as LogFilter[]).map((id) => (
              <button key={id} type="button" className={`pill${filter === id ? " active" : ""}`} onClick={() => setFilter(id)}>
                {id === "all" ? "All" : id === "wifi" ? "Wi-Fi" : "Bluetooth"}
              </button>
            ))}
          </div>
          <button className="clear-btn" type="button" onClick={() => void onClear()}>
            Clear
          </button>
        </div>
      </header>

      <section className="conn-card" aria-label="Connections">
        <article className="tile">
          <div className="tile-top">
            <span className="radio wifi">Wi-Fi</span>
            <span className="state">
              <span className={`dot${wifi?.connected ? "" : " off"}`} />
              {wifi?.connected ? "Connected" : "Offline"}
            </span>
          </div>
          <p className="tile-meta">
            <span>{wifi?.label ?? "http://evapulse.local"}</span> · Avg {avgLabel(wifi?.avgKbps ?? null)}
          </p>
        </article>
        <article className="tile">
          <div className="tile-top">
            <span className="radio ble">Bluetooth</span>
            <span className="state">
              <span className={`dot${ble?.connected ? "" : " off"}`} />
              {ble?.connected ? "Connected" : "Standby"}
            </span>
          </div>
          <p className="tile-meta">
            <span>{ble?.label ?? "EvaPulse-Sync"}</span> · Avg {avgLabel(ble?.avgKbps ?? null)}
          </p>
        </article>
      </section>

      <section className="list" aria-label="Transfer history">
        {visible.length === 0 && <p className="empty">No transfers in this view.</p>}
        {visible.map((log) => (
          <button
            key={log.id}
            type="button"
            className={`log-row${openId === log.id ? " open" : ""}`}
            onClick={() => setOpenId((current) => (current === log.id ? null : log.id))}
          >
            <div className="row-main">
              <div className="meta">
                <span className="title">{log.title}</span>
                <span className={`kind ${log.transport}`}>{log.transport === "wifi" ? "Wi-Fi" : "Bluetooth"}</span>
              </div>
              <div className="row-side">
                <span className={`log-status ${log.ok ? "ok" : "fail"}`}>{log.ok ? "✓ Sent" : "✕ Failed"}</span>
                <span className="time">{formatTimeLabel(log.timestamp)}</span>
              </div>
            </div>
            <p className="stats">{statsLine(log)}</p>
            <div className={`speed ${log.ok ? log.transport : "fail"}`} aria-hidden="true">
              <i style={{ width: `${log.percent}%` }} />
            </div>
            <p className="detail">{log.detail}</p>
          </button>
        ))}
      </section>
      {error && <p className="error-note">{error}</p>}
    </>
  );
}
