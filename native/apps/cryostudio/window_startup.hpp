#pragma once
#include <optional>
#include <string>
namespace cryo::app { class AppState; }
namespace cryostudio {
// Session-only destination. Never persisted into the design document.
struct WindowDocumentSession { std::optional<std::string> activeDocumentPath; };
// UTF-8 paths. Failed reads/loads preserve the prior destination; loadDesign owns document adoption.
bool openWindowDesign(cryo::app::AppState&, WindowDocumentSession&, const std::string& path, std::string& error);
// Uses the app's document-preserving writer and atomic replacement. Destination changes only on success.
// E17 1A.2: a successful write also marks the document saved (AppState::markDocumentSaved), so the
// written bytes become the baseline documentDirty() compares against. A failed write changes neither.
bool saveWindowDesign(cryo::app::AppState&, WindowDocumentSession&, const std::string& path, std::string& error);
// E17 1A.2: replace the document with a clean Untitled demo: AppState::newDesign with the native
// interactive defaults, then the demo graph (setGraph), then markDocumentSaved, then clear the
// destination. Nothing of the previous design (ambient, plate, Workshop, backing document) carries
// over. An unknown id fails with "unknown demo id '<id>'" and changes nothing.
bool openWindowDemo(cryo::app::AppState&, WindowDocumentSession&, const std::string& demoId, std::string& error);
} // namespace cryostudio
