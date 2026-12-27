#include "ve_app.h"
#include "media_prep.h"
#include "project_store.h"
#include "timeline_history.h"
#include "content/opendialog/opendialog.h"
#include "helper/path_utils.h"

namespace XER::VideoEditor::Ui2 {

bool VeApp::LoadProject(const std::string& utf8_path) {
    std::string error;
    Project loaded;
    if (!XER::VideoEditor::ProjectStore::Load(
            XER::Helper::Path::NormalizeUtf8Path(utf8_path), &loaded,
            &error)) {
        SetStatus("Open failed: " + error, true);
        return false;
    }
    if (history_ != nullptr) history_->Clear();
    if (media_prep_ != nullptr) media_prep_->CancelAllQueued();
    project_ = std::move(loaded);
    if (project_.tracks.empty()) {
        EnsureTimelineDocument();   // seed the editable grid
    }
    project_path_ =
        XER::Helper::Path::NormalizeUtf8Path(utf8_path);
    playhead_ = 0.0;
    NotifyTimelineChanged();
    InitAutosave();
    CheckAutosaveRecovery();
    project_dirty_ = false;   // matches the file on disk
    autosave_.ClearDirty();
    SyncAutosaveBadge();
    SetStatus("Opened " +
              XER::Helper::Path::ToUtf8(
                  XER::Helper::Path::FromUtf8(project_path_).filename()));
    RebuildMenus();
    return true;
}

void VeApp::OpenProjectInteractive() {
    // Guard first — a cancelled prompt must not strand the picker on
    // an op the user just aborted (legacy OpenProject parity).
    RunCloseGuard(
        [this] {
            namespace OD = XER::Content::OpenDialog;
            OD::Options options;
            options.title = "Open project";
            options.filters = OD::Presets::WithAllFiles(
                {{"XER project", "*.xerproj"}});
            const OD::Result result = OD::OpenFileRead(options);
            if (!result.confirmed || result.paths.empty()) return;
            LoadProject(result.paths.front());
        },
        /*for_window_close=*/false);
}

bool VeApp::SaveProject(bool choose_path) {
    auto destination = project_path_;
    if (project_path_.empty() || choose_path) {
        namespace OD = XER::Content::OpenDialog;
        OD::Options options;
        options.title = "Save project";
        options.filters = OD::Presets::WithAllFiles(
            {{"XER project", "*.xerproj"}});
        options.default_name = project_name_.empty()
                                   ? "untitled.xerproj"
                                   : project_name_ + ".xerproj";
        options.default_extension = "xerproj";
        const OD::Result result = OD::OpenFileWrite(options);
        if (!result.confirmed || result.paths.empty()) return false;
        destination =
            XER::Helper::Path::NormalizeUtf8Path(result.paths.front());
    }
    std::string error;
    if (!XER::VideoEditor::ProjectStore::Save(project_, destination,
                                              &error)) {
        SetStatus("Save failed: " + error, true);
        return false;
    }
    project_path_ = std::move(destination);
    InitAutosave();           // bind to a first-saved/renamed path
    autosave_.ClearDirty();
    project_dirty_ = false;
    SyncAutosaveBadge();
    SetStatus("Saved " +
              XER::Helper::Path::ToUtf8(
                  XER::Helper::Path::FromUtf8(project_path_).filename()));
    RebuildMenus();
    return true;
}

bool VeApp::SaveProjectInteractive(bool choose_path) {
    return SaveProject(choose_path);
}

// Headless save seam for the smoke harness — no picker, no guard.
bool VeApp::SaveProjectAs(const std::string& utf8_path) {
    if (utf8_path.empty()) return false;
    const auto previous = project_path_;
    project_path_ = XER::Helper::Path::NormalizeUtf8Path(utf8_path);
    if (SaveProject(false)) return true;
    project_path_ = previous;
    return false;
}

}  // namespace XER::VideoEditor::Ui2
