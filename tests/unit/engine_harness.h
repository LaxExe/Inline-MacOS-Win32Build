#pragma once

// A text editor made of a string and a caret, driven through the real TypingEngine exactly the way an app and
// the OS would drive it: the engine sees the key first, may inject edits, and may swallow the key.

#include "core/engine/typing_engine.h"
#include "core/buffers/word_boundary.h"
#include <gtest/gtest.h>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct FakeDoc {
    std::wstring text;
    size_t caret = 0;
    bool secure = false;
    void insert(const std::wstring& s) { text.insert(caret, s); caret += s.size(); }
    void backspace() { if (caret > 0) text.erase(--caret, 1); }
};

class Harness : public IInjector, public IFocusGuard, public ICaretContext {
public:
    enum class ProbeMode { Prompt, Late, Unavailable, Never };

    explicit Harness(bool strict = true) : engine(ports(), EngineOptions{strict}) {
        engine.loadDictionaries("dictionaries/frequency_dictionary_en_82_765.txt",
                                "dictionaries/frequency_bigramdictionary_en_243_342.txt");
        docs.resize(1);
        engine.notifyCaretJump(CaretJump::Focus);
        pump();
    }

    // IInjector
    void start() override {}
    void stop() override {}
    void enqueue(const InjectionOp& op) override { executeImmediate(op); }
    void clearQueue() override {}
    void setValidToken(InjectionOp::Source, int) override {}
    bool executeImmediate(const InjectionOp& op) override {
        if (refuseInjection) return false;
        ops.push_back(op);
        if (!op.before.empty()) { // the promise that direct replacement relies on
            const std::wstring here = before();
            const size_t n = op.before.size();
            EXPECT_GE(n, static_cast<size_t>(op.count));
            EXPECT_TRUE(here.size() >= n && here.compare(here.size() - n, n, op.before) == 0)
                << std::string(op.before.begin(), op.before.end()) << " | " << std::string(here.begin(), here.end());
            ++editsWithKnownText;
        }
        for (int i = 0; i < op.count; ++i) doc().backspace();
        doc().insert(op.text);
        return true;
    }
    // IFocusGuard
    FieldSafety fieldSafety() override { return safetyOverride ? *safetyOverride : (doc().secure ? FieldSafety::Secure : FieldSafety::Safe); }
    bool isAppExcluded(const std::vector<std::string>& apps) override { return !apps.empty() && excluded; }
    // ICaretContext
    void requestProbe(uint64_t id) override { wanted = id; keysUntilProbe = probeMode == ProbeMode::Late ? lateKeys : 0; }
    CaretProbe probeResult(uint64_t id) override {
        if (id == doneId) return result;
        return {};
    }

    // Lets the asynchronous probe run, as the platform worker would between keystrokes.
    void pump() {
        if (wanted == doneId || probeMode == ProbeMode::Never) return;
        if (keysUntilProbe-- > 0) return;
        doneId = wanted;
        result = {};
        if (probeMode == ProbeMode::Unavailable || doc().secure) {
            result.status = CaretProbe::Status::Unavailable;
            return;
        }
        result.status = CaretProbe::Status::Known;
        const size_t from = doc().caret > 200 ? doc().caret - 200 : 0;
        result.truncated = from > 0;
        result.textBefore = doc().text.substr(from, doc().caret - from);
        result.typedByEnd = engine.charsSinceJump();
    }

    bool key(const KeyEvent& ev) {
        const bool swallowed = engine.onKey(ev, canSwallow);
        lastSwallowed = swallowed;
        if (!swallowed) deliver(ev);
        pump();
        return swallowed;
    }
    void deliver(const KeyEvent& ev) {
        if (ev.isShortcut) { doc().insert(clipboard); return; } // Ctrl+V
        switch (ev.key) {
            case KeyCode::Backspace: doc().backspace(); break;
            case KeyCode::Return: doc().insert(L"\n"); break;
            case KeyCode::Tab: doc().insert(L"\t"); break;
            case KeyCode::LeftArrow: if (doc().caret > 0) --doc().caret; break;
            case KeyCode::RightArrow: if (doc().caret < doc().text.size()) ++doc().caret; break;
            case KeyCode::Home: doc().caret = 0; break;
            case KeyCode::End: doc().caret = doc().text.size(); break;
            default: if (ev.ch) doc().insert(std::wstring(1, ev.ch)); break;
        }
    }
    void type(const std::wstring& s) {
        for (wchar_t c : s) {
            if (c == L'\b') press(KeyCode::Backspace);
            else if (c == L'\n') press(KeyCode::Return);
            else if (c == L'\t') press(KeyCode::Tab);
            else { KeyEvent ev; ev.ch = c; key(ev); }
        }
    }
    bool press(KeyCode k) { KeyEvent ev; ev.key = k; return key(ev); }
    void paste(const std::wstring& s) { clipboard = s; KeyEvent ev; ev.ch = L'v'; ev.mods = Mod::Control; ev.isShortcut = true; key(ev); }
    void click(size_t pos) { doc().caret = std::min(pos, doc().text.size()); engine.notifyCaretJump(CaretJump::Click); pump(); }
    void focus(size_t index) { active = index; engine.notifyCaretJump(CaretJump::Focus); pump(); }

    FakeDoc& doc() { return docs[active]; }
    const std::wstring& text() { return doc().text; }
    std::wstring before() { return doc().text.substr(0, doc().caret); }

    std::vector<FakeDoc> docs{FakeDoc{}};
    size_t editsWithKnownText = 0;
    size_t active = 0;
    ProbeMode probeMode = ProbeMode::Prompt;
    int lateKeys = 2;
    bool canSwallow = true;
    bool refuseInjection = false;
    bool excluded = false;
    bool lastSwallowed = false;
    std::optional<FieldSafety> safetyOverride;
    std::vector<InjectionOp> ops;
    std::wstring clipboard;
    uint64_t wanted = 0, doneId = 0;
    int keysUntilProbe = 0;
    CaretProbe result;
    TypingEngine engine;

private:
    EnginePorts ports() {
        EnginePorts p;
        p.injector = this;
        p.guard = this;
        p.caretContext = this;
        return p;
    }
};
