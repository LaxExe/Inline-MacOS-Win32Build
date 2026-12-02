#pragma once

#include <string>
#include <unordered_map>

enum class UndoAction {
    NormalDelete,
    RevertCorrection,
    RevertGhostAccept
};

struct UndoActionResult {
    UndoAction type = UndoAction::NormalDelete;
    std::wstring revertedText;
    std::wstring correctedText;
};

struct CorrectResult {
    bool suppressed = false;
};

class UndoStateMachine {
public:
    UndoStateMachine();

    CorrectResult onWordCorrected(const std::wstring& original, const std::wstring& corrected);
    void onGhostAccepted(const std::wstring& acceptedText, const std::wstring& priorWordBuffer = L"");
    UndoActionResult onBackspace();
    void onOtherKey();
    void reset();

    bool isEligibleForUndo() const { return state_ == State::EligibleForUndo; }
    std::wstring getLastOriginal() const { return lastOriginal_; }
    std::wstring getLastCorrected() const { return lastCorrected_; }

private:
    enum class State {
        Idle,
        EligibleForUndo,
        EligibleForGhostUndo,
        Suppressed
    };

    State state_ = State::Idle;
    std::wstring lastOriginal_;
    std::wstring lastCorrected_;
    std::wstring suppressedWord_;
    // Adaptive session learning: if the user undoes the exact same word >= 2 times in a session,
    // automatically suppress further autocorrections on that word until buffer purge / reset.
    std::unordered_map<std::wstring, int> sessionRejectCounts_;
};
