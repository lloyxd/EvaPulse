import { useEffect, useMemo, useRef, useState, type DragEvent } from "react";
import {
  formatClock,
  panToX,
  prepareStaging,
  startTransfer,
  subscribeTransfer,
  uploadStaging,
} from "../api";
import type {
  FitMode,
  PageId,
  PanChoice,
  PrepareResponse,
  QualityPreset,
  SendMode,
  StageUploadResponse,
  Transport,
} from "../types";

interface SendWizardProps {
  onNavigate: (page: PageId) => void;
}

const MODES: { id: SendMode; title: string; copy: string }[] = [
  { id: "av", title: "Video + Sound", copy: "Plays video on screen and its sound on speaker" },
  { id: "video", title: "Video Only", copy: "Plays on screen with no sound" },
  { id: "sound", title: "Sound Only", copy: "Plays music on speaker, keeps screen as is" },
  { id: "mix", title: "Image or Mix", copy: "Pick screen visual and speaker sound separately" },
];

function UploadIcon() {
  return (
    <svg viewBox="0 0 24 24" aria-hidden="true">
      <path d="M12 16V6" />
      <path d="m8 9 4-4 4 4" />
      <path d="M5 18h14" />
    </svg>
  );
}

function Dropzone({
  label,
  tone,
  hint,
  accept,
  file,
  onFile,
}: {
  label: string;
  tone: "both" | "screen" | "speaker";
  hint: string;
  accept: string;
  file: File | null;
  onFile: (file: File | null) => void;
}) {
  const [over, setOver] = useState(false);

  function take(list: FileList | null) {
    const next = list?.[0] ?? null;
    if (next) onFile(next);
  }

  function onDrop(event: DragEvent<HTMLLabelElement>) {
    event.preventDefault();
    setOver(false);
    take(event.dataTransfer.files);
  }

  return (
    <div className="drop">
      <p className={`drop-label ${tone}`}>{label}</p>
      <label
        className={`drop-well${over ? " over" : ""}`}
        onDragOver={(event) => {
          event.preventDefault();
          setOver(true);
        }}
        onDragLeave={() => setOver(false)}
        onDrop={onDrop}
      >
        <UploadIcon />
        {file ? (
          <strong>{file.name}</strong>
        ) : (
          <p>
            {hint}, or <em>browse</em>
          </p>
        )}
        <input
          className="hidden-file"
          type="file"
          accept={accept}
          onChange={(event) => take(event.target.files)}
        />
      </label>
    </div>
  );
}

function cropBox(sourceW: number, sourceH: number, pan: PanChoice) {
  const sourceAspect = sourceW / sourceH;
  if (sourceAspect >= 1) {
    const width = (1 / sourceAspect) * 100;
    const left = pan === "left" ? 0 : pan === "right" ? 100 - width : (100 - width) / 2;
    return { left, top: 0, width, height: 100, shade: "x" as const };
  }
  const height = sourceAspect * 100;
  const top = (100 - height) / 2;
  return { left: 0, top, width: 100, height, shade: "y" as const };
}

function objectPosition(pan: PanChoice): string {
  if (pan === "left") return "0% 50%";
  if (pan === "right") return "100% 50%";
  return "50% 50%";
}

export default function SendWizard({ onNavigate }: SendWizardProps) {
  const [step, setStep] = useState<1 | 2 | 3>(1);
  const [mode, setMode] = useState<SendMode>("av");
  const [visualFile, setVisualFile] = useState<File | null>(null);
  const [audioFile, setAudioFile] = useState<File | null>(null);
  const [job, setJob] = useState<StageUploadResponse | null>(null);
  const [fitMode, setFitMode] = useState<FitMode>("crop");
  const [pan, setPan] = useState<PanChoice>("center");
  const [trimOn, setTrimOn] = useState(false);
  const [trimStart, setTrimStart] = useState(0);
  const [trimEnd, setTrimEnd] = useState(0);
  const [includeSound, setIncludeSound] = useState(true);
  const [preset, setPreset] = useState<QualityPreset>("auto");
  const [prepared, setPrepared] = useState<PrepareResponse | null>(null);
  const [transport, setTransport] = useState<Transport>("wifi");
  const [busy, setBusy] = useState(false);
  const [preparing, setPreparing] = useState(false);
  const [percent, setPercent] = useState(0);
  const [sent, setSent] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const stopEvents = useRef<(() => void) | null>(null);

  const duration = job?.durationSec ?? 0;
  const hasDuration = duration > 0;
  const skipFraming = Boolean(job && !job.hasVisual);
  const previewUrl = job?.previewUrl ?? null;
  const sourceW = job?.sourceWidth || 16;
  const sourceH = job?.sourceHeight || 9;
  const box = cropBox(sourceW, sourceH, pan);

  useEffect(() => () => stopEvents.current?.(), []);

  const canContinueChoose = useMemo(() => {
    if (mode === "mix") return Boolean(visualFile);
    if (mode === "sound") return Boolean(audioFile);
    return Boolean(visualFile);
  }, [mode, visualFile, audioFile]);

  function resetFiles(next: SendMode) {
    setMode(next);
    setVisualFile(null);
    setAudioFile(null);
  }

  async function onChooseContinue() {
    setBusy(true);
    setError(null);
    try {
      const visual = mode === "sound" ? null : visualFile;
      const audio = mode === "sound" || mode === "mix" ? audioFile : null;
      const staged = await uploadStaging(mode, visual, audio);
      setJob(staged);
      setIncludeSound(staged.hasAudio && mode !== "video");
      setTrimStart(0);
      setTrimEnd(staged.durationSec ?? 0);
      setTrimOn(false);
      setPrepared(null);
      setSent(false);
      setPercent(0);
      setStep(2);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not upload that file.");
    } finally {
      setBusy(false);
    }
  }

  async function onPrepareContinue() {
    if (!job) return;
    setPreparing(true);
    setError(null);
    try {
      const result = await prepareStaging(job.jobId, {
        fitMode,
        panX: panToX(pan),
        trimStart: trimOn ? trimStart : 0,
        trimEnd: trimOn ? trimEnd : job.durationSec,
        includeSound: mode === "video" ? false : includeSound,
        qualityPreset: preset,
      });
      setPrepared(result);
      if (!result.fitsDevice) {
        setError("This send is a bit large for EvaPulse. Try a shorter trim or a simpler optimize setting.");
        return;
      }
      setStep(3);
    } catch (err) {
      setError(err instanceof Error ? err.message : "Could not prepare this media.");
    } finally {
      setPreparing(false);
    }
  }

  async function onSend() {
    if (!job) return;
    setBusy(true);
    setSent(false);
    setPercent(0);
    setError(null);
    stopEvents.current?.();
    try {
      const started = await startTransfer(job.jobId, transport);
      stopEvents.current = subscribeTransfer(
        started.transferId,
        (event) => {
          setPercent(event.percent);
          if (event.done) {
            setBusy(false);
            if (event.ok) {
              setSent(true);
              setPercent(100);
            } else {
              setError(event.error || event.message || "The transfer did not finish.");
            }
            stopEvents.current?.();
          }
        },
        (message) => {
          setBusy(false);
          setError(message);
        },
      );
    } catch (err) {
      setBusy(false);
      setError(err instanceof Error ? err.message : "Could not start the transfer.");
    }
  }

  const screenPill =
    prepared?.screenTarget?.label ||
    (job?.visualKind === "image" ? "Screen: Image" : job?.hasVisual ? "Screen: Video" : null);
  const speakerPill =
    prepared?.speakerTarget?.label ||
    (mode === "video" || !includeSound ? "No Sound" : mode === "sound" || mode === "mix" ? "Speaker: Music" : "Speaker: Synced Sound");

  return (
    <>
      <header className="topbar">
        <h1>{step === 1 ? "Send Media" : step === 2 ? (skipFraming ? "Prepare" : "Frame & Prepare") : "Send to EvaPulse"}</h1>
        <div className="steps" aria-label="Send steps">
          <span className={step === 1 ? "now" : "done"}>{step > 1 ? "1. Choose ✓" : "1. Choose"}</span>
          <span className="dotsep">·</span>
          <span className={step === 2 ? "now" : step > 2 ? "done" : ""}>{step > 2 ? "2. Frame ✓" : "2. Frame"}</span>
          <span className="dotsep">·</span>
          <span className={step === 3 ? "now" : ""}>3. Send</span>
        </div>
      </header>

      {step === 1 && (
        <>
          <div className="modes" role="radiogroup" aria-label="What to send">
            {MODES.map((item) => (
              <button
                key={item.id}
                className={`mode${mode === item.id ? " selected" : ""}`}
                type="button"
                role="radio"
                aria-checked={mode === item.id}
                onClick={() => resetFiles(item.id)}
              >
                <span className="mode-icon">
                  {item.id === "av" && (
                    <svg viewBox="0 0 24 24" stroke="#A9DFD8">
                      <rect x="3" y="5" width="12" height="10" rx="1.5" />
                      <path d="M17 9.5v5M19.5 8v8" />
                    </svg>
                  )}
                  {item.id === "video" && (
                    <svg viewBox="0 0 24 24" stroke="#20AEF3">
                      <rect x="3" y="5" width="18" height="14" rx="2" />
                      <path d="m10 9 5 3-5 3z" />
                    </svg>
                  )}
                  {item.id === "sound" && (
                    <svg viewBox="0 0 24 24" stroke="#FEB95A">
                      <path d="M4 10v4h3l5 4V6L7 10H4z" />
                      <path d="M16 9.5a3.5 3.5 0 0 1 0 5" />
                    </svg>
                  )}
                  {item.id === "mix" && (
                    <svg viewBox="0 0 24 24" stroke="#F2C8ED">
                      <rect x="3" y="6" width="10" height="10" rx="1.5" />
                      <path d="M16 9v6M19 8v8" />
                    </svg>
                  )}
                </span>
                <span>
                  <strong>{item.title}</strong>
                  <span>{item.copy}</span>
                </span>
              </button>
            ))}
          </div>

          <div className={`uploads${mode === "mix" ? " pair" : ""}`}>
            {mode === "av" && (
              <Dropzone label="Screen + Speaker" tone="both" hint="Drop a video file here" accept="video/*" file={visualFile} onFile={setVisualFile} />
            )}
            {mode === "video" && (
              <Dropzone label="Screen Only" tone="screen" hint="Drop a video or GIF here — sound will be removed" accept="video/*,image/gif" file={visualFile} onFile={setVisualFile} />
            )}
            {mode === "sound" && (
              <Dropzone label="Speaker Only" tone="speaker" hint="Drop a song or audio file here" accept="audio/*" file={audioFile} onFile={setAudioFile} />
            )}
            {mode === "mix" && (
              <>
                <Dropzone label="For Screen" tone="screen" hint="Image or Video" accept="image/*,video/*" file={visualFile} onFile={setVisualFile} />
                <Dropzone label="For Speaker (Optional)" tone="speaker" hint="Song or Audio" accept="audio/*" file={audioFile} onFile={setAudioFile} />
              </>
            )}
          </div>

          <div className="actions end">
            <button className="continue" type="button" disabled={!canContinueChoose || busy} onClick={() => void onChooseContinue()}>
              {busy ? "Uploading…" : "Continue →"}
            </button>
          </div>
        </>
      )}

      {step === 2 && job && (
        <>
          {!skipFraming && (
            <>
              <div className="frame-modes" role="group" aria-label="Framing">
                <button className={`frame-mode${fitMode === "crop" ? " on" : ""}`} type="button" onClick={() => setFitMode("crop")}>
                  <strong>Fill Screen</strong>
                  <span>Crops to fill the whole screen</span>
                </button>
                <button className={`frame-mode${fitMode === "letterbox" ? " on" : ""}`} type="button" onClick={() => setFitMode("letterbox")}>
                  <strong>Fit Whole Picture</strong>
                  <span>Keeps the whole picture, with calm bars if needed</span>
                </button>
              </div>

              <section className="preview-card">
                <div className="previews">
                  <div className="pane">
                    <h2>Original</h2>
                    <div className="src">
                      {previewUrl && <img src={previewUrl} alt="Original preview" />}
                      {fitMode === "crop" ? (
                        <>
                          {box.shade === "x" && (
                            <>
                              <div className="shade" style={{ left: 0, top: 0, width: `${box.left}%`, height: "100%" }} />
                              <div className="shade" style={{ right: 0, top: 0, width: `${100 - box.left - box.width}%`, height: "100%" }} />
                            </>
                          )}
                          <div className="crop" style={{ left: `${box.left}%`, top: `${box.top}%`, width: `${box.width}%`, height: `${box.height}%` }} />
                        </>
                      ) : (
                        <div className="fit-ring" />
                      )}
                    </div>
                    {fitMode === "crop" && (
                      <div className="nudge">
                        {(["left", "center", "right"] as PanChoice[]).map((choice) => (
                          <button key={choice} type="button" className={pan === choice ? "on" : ""} onClick={() => setPan(choice)}>
                            {choice === "left" ? "Pan Left" : choice === "right" ? "Pan Right" : "Center"}
                          </button>
                        ))}
                      </div>
                    )}
                  </div>
                  <div className="pane screen">
                    <h2>On EvaPulse Screen</h2>
                    <div className="device-wrap">
                      <div className="device">
                        {previewUrl && (
                          <img
                            className={fitMode === "crop" ? "fill" : "fit"}
                            src={previewUrl}
                            alt="EvaPulse screen preview"
                            style={{ objectPosition: fitMode === "crop" ? objectPosition(pan) : "50% 50%" }}
                          />
                        )}
                      </div>
                    </div>
                  </div>
                </div>
              </section>
            </>
          )}

          <section className="settings">
            <div className="set">
              <h3>Trim</h3>
              <div className="trim-pills">
                <button className={`pill${!trimOn ? " on" : ""}`} type="button" onClick={() => setTrimOn(false)} disabled={!hasDuration}>
                  Full
                </button>
                <button className={`pill${trimOn ? " on" : ""}`} type="button" onClick={() => setTrimOn(true)} disabled={!hasDuration}>
                  Trim
                </button>
              </div>
              {hasDuration && trimOn && (
                <>
                  <div className="range">
                    <div className="sel" style={{ left: `${(trimStart / duration) * 100}%`, width: `${((trimEnd - trimStart) / duration) * 100}%` }} />
                    <input
                      type="range"
                      min={0}
                      max={duration}
                      step={0.1}
                      value={trimStart}
                      aria-label="Trim start"
                      onChange={(event) => setTrimStart(Math.min(Number(event.target.value), trimEnd - 0.1))}
                    />
                    <input
                      type="range"
                      min={0}
                      max={duration}
                      step={0.1}
                      value={trimEnd}
                      aria-label="Trim end"
                      onChange={(event) => setTrimEnd(Math.max(Number(event.target.value), trimStart + 0.1))}
                    />
                  </div>
                  <div className="times">
                    <span>{formatClock(trimStart)}</span>
                    <span>{formatClock(trimEnd)}</span>
                  </div>
                </>
              )}
            </div>

            <div className="set sound">
              <h3>Include Sound</h3>
              <button
                className={`toggle${includeSound ? " on" : ""}`}
                type="button"
                aria-pressed={includeSound}
                disabled={mode === "video" || mode === "sound"}
                onClick={() => setIncludeSound((value) => !value)}
              >
                <span className="switch">
                  <i />
                </span>
                <span>{includeSound ? "On" : "Off"}</span>
              </button>
            </div>

            <div className="set">
              <h3>Auto-Optimize</h3>
              <div className="opt-pills">
                {(["auto", "smoother", "sharper"] as QualityPreset[]).map((id) => (
                  <button key={id} className={`pill${preset === id ? " on" : ""}`} type="button" onClick={() => setPreset(id)}>
                    {id === "auto" ? "Auto" : id === "smoother" ? "Smoother" : "Sharper"}
                  </button>
                ))}
              </div>
              <p className="ready">{preparing ? "Preparing for EvaPulse…" : "✓ Ready for EvaPulse"}</p>
            </div>
          </section>

          <div className="actions">
            <button className="back" type="button" onClick={() => setStep(1)}>
              ← Back
            </button>
            <button className="continue" type="button" disabled={preparing} onClick={() => void onPrepareContinue()}>
              {preparing ? "Preparing for EvaPulse…" : "Continue →"}
            </button>
          </div>
        </>
      )}

      {step === 3 && job && (
        <>
          <section className="summary" aria-label="What will be sent">
            <div className="summary-left">
              <div className="thumb">{previewUrl ? <img src={previewUrl} alt="" /> : null}</div>
              <h2>{job.title}</h2>
            </div>
            <div className="pills">
              {screenPill && <span className="dest sky">{screenPill.startsWith("Screen:") ? screenPill : `Screen: ${screenPill}`}</span>}
              <span className="dest peach">{speakerPill.startsWith("Speaker:") || speakerPill === "No Sound" ? speakerPill : `Speaker: ${speakerPill}`}</span>
            </div>
          </section>

          <div className="methods" role="radiogroup" aria-label="Transfer method">
            <button type="button" className={`method${transport === "wifi" ? " selected" : ""}`} role="radio" aria-checked={transport === "wifi"} onClick={() => setTransport("wifi")}>
              <div className="method-top">
                <span className="method-ico" aria-hidden="true">
                  <svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="#20AEF3" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round">
                    <path d="M5 12.5a9.5 9.5 0 0 1 14 0" />
                    <path d="M8 15.5a5.5 5.5 0 0 1 8 0" />
                    <circle cx="12" cy="19" r="1.2" fill="#20AEF3" stroke="none" />
                  </svg>
                </span>
                <span className="rec">Recommended</span>
              </div>
              <h3>Wi-Fi</h3>
              <p>Fastest way to send videos and music</p>
            </button>
            <button type="button" className={`method${transport === "ble" ? " selected" : ""}`} role="radio" aria-checked={transport === "ble"} onClick={() => setTransport("ble")}>
              <div className="method-top">
                <span className="method-ico" aria-hidden="true">
                  <svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="#F2C8ED" strokeWidth="1.8" strokeLinecap="round" strokeLinejoin="round">
                    <path d="M7 7.5 17 16.5 12 21V3l5 4.5L7 16.5" />
                  </svg>
                </span>
              </div>
              <h3>Bluetooth</h3>
              <p>Direct transfer without Wi-Fi</p>
            </button>
          </div>

          <section className="send-card">
            <button className="send-btn" type="button" disabled={busy} onClick={() => void onSend()}>
              {transport === "wifi" ? "Send via Wi-Fi" : "Send via Bluetooth"}
            </button>
            <div>
              <div className="progress-row">
                <p className="progress-label">
                  {sent ? "Sent & playing on EvaPulse!" : busy ? `Sending to EvaPulse… ${Math.round(percent)}%` : "Ready to send"}
                </p>
              </div>
              <div className="bar" aria-hidden="true">
                <i style={{ width: `${sent ? 100 : percent}%` }} />
              </div>
              <p className="progress-note">{sent ? "You can head Home to see it playing." : "Starts playing automatically when done."}</p>
            </div>
            {sent && (
              <button className="cta" type="button" onClick={() => onNavigate("home")}>
                Go Home
              </button>
            )}
          </section>

          <button className="back" type="button" onClick={() => setStep(2)}>
            ← Back
          </button>
        </>
      )}

      {error && <p className="error-note">{error}</p>}
    </>
  );
}
