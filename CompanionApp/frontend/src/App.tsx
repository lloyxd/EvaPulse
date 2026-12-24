import { useState } from "react";
import HomePage from "./pages/HomePage";
import LibraryPage from "./pages/LibraryPage";
import LogsPage from "./pages/LogsPage";
import SendWizard from "./pages/SendWizard";
import type { PageId } from "./types";

function IconHome() {
  return (
    <svg viewBox="0 0 24 24" aria-hidden="true">
      <path d="M4 10.5 12 4l8 6.5V20a1 1 0 0 1-1 1h-5v-6H10v6H5a1 1 0 0 1-1-1v-9.5z" />
    </svg>
  );
}

function IconSend() {
  return (
    <svg viewBox="0 0 24 24" aria-hidden="true">
      <path d="M12 5v14M5 12h14" />
    </svg>
  );
}

function IconLibrary() {
  return (
    <svg viewBox="0 0 24 24" aria-hidden="true">
      <rect x="4" y="4" width="7" height="7" rx="1.5" />
      <rect x="13" y="4" width="7" height="7" rx="1.5" />
      <rect x="4" y="13" width="7" height="7" rx="1.5" />
      <rect x="13" y="13" width="7" height="7" rx="1.5" />
    </svg>
  );
}

function IconLogs() {
  return (
    <svg viewBox="0 0 24 24" aria-hidden="true">
      <path d="M4 12h3l2.2-5.5L13 18l2.2-6H20" />
    </svg>
  );
}

export default function App() {
  const [page, setPage] = useState<PageId>("home");

  return (
    <div className="app">
      <nav className="rail" aria-label="Main">
        <button className={`rail-btn${page === "home" ? " active" : ""}`} type="button" aria-label="Home" title="Home" onClick={() => setPage("home")}>
          <IconHome />
        </button>
        <button className={`rail-btn${page === "send" ? " active" : ""}`} type="button" aria-label="Send" title="Send" onClick={() => setPage("send")}>
          <IconSend />
        </button>
        <button className={`rail-btn${page === "library" ? " active" : ""}`} type="button" aria-label="Library" title="Library" onClick={() => setPage("library")}>
          <IconLibrary />
        </button>
        <button className={`rail-btn${page === "logs" ? " active" : ""}`} type="button" aria-label="Transfer Logs" title="Transfer Logs" onClick={() => setPage("logs")}>
          <IconLogs />
        </button>
      </nav>
      <div className="main">
        {page === "home" && <HomePage onNavigate={setPage} />}
        {page === "send" && <SendWizard onNavigate={setPage} />}
        {page === "library" && <LibraryPage />}
        {page === "logs" && <LogsPage />}
      </div>
    </div>
  );
}
