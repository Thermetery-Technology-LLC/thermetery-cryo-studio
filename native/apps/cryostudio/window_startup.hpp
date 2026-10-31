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
bool saveWindowDesign(const cryo::app::AppState&, WindowDocumentSession&, const std::string& path, std::string& error);
} // namespace cryostudio
