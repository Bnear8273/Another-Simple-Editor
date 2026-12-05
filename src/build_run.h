#pragma once
#include <memory>
class EditorFrame;
class wxStyledTextEvent;
class BuildRunManager {
public:
    explicit BuildRunManager(EditorFrame* frame);
    ~BuildRunManager();
    void Start(bool run);
    void ShowOutputs();
    void Modified(const wxStyledTextEvent& event);
    void DocumentChanged();
    void ApplyAppearance();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
