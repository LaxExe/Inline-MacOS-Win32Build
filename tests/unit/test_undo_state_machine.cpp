#include <gtest/gtest.h>
#include "core/undo/undo_state_machine.h"

TEST(UndoStateMachine, BackspaceImmediatelyAfterCorrectionReverts) {
    UndoStateMachine sm;
    sm.onWordCorrected(/*original=*/L"teh", /*corrected=*/L"the");
    auto action = sm.onBackspace();
    EXPECT_EQ(action.type, UndoAction::RevertCorrection);
    EXPECT_EQ(action.revertedText, L"teh");
    EXPECT_EQ(action.correctedText, L"the");
}
TEST(UndoStateMachine, TypingOtherCharClearsUndoEligibility) {
    UndoStateMachine sm;
    sm.onWordCorrected(L"teh", L"the");
    sm.onOtherKey(); // user typed something else — undo window closes
    auto action = sm.onBackspace();
    EXPECT_EQ(action.type, UndoAction::NormalDelete);
}
TEST(UndoStateMachine, NoLoopOnRepeatedCorrectRevert) {
    UndoStateMachine sm;
    sm.onWordCorrected(L"teh", L"the");
    sm.onBackspace();                 // reverts to "teh", suppress scoped to this occurrence
    auto secondAttempt = sm.onWordCorrected(L"teh", L"the"); // same occurrence, should be suppressed
    EXPECT_TRUE(secondAttempt.suppressed);
}
TEST(UndoStateMachine, SuppressClearsOnManualEdit) {
    UndoStateMachine sm;
    sm.onWordCorrected(L"teh", L"the");
    sm.onBackspace();
    sm.onOtherKey(); // user manually edits the reverted word — suppress must clear
    auto thirdAttempt = sm.onWordCorrected(L"teh", L"the");
    EXPECT_FALSE(thirdAttempt.suppressed);
}
TEST(UndoStateMachine, BackspaceImmediatelyAfterGhostAcceptRevertsFullAcceptedSpan) {
    UndoStateMachine sm;
    sm.onGhostAccepted(L" the meeting tomorrow");
    auto action = sm.onBackspace();
    EXPECT_EQ(action.type, UndoAction::RevertGhostAccept);
    EXPECT_EQ(action.correctedText, L" the meeting tomorrow");
    EXPECT_TRUE(action.revertedText.empty());
}

TEST(UndoStateMachine, ExposesLastOriginalAndCorrectedWhenEligible) {
    UndoStateMachine sm;
    EXPECT_FALSE(sm.isEligibleForUndo());
    sm.onWordCorrected(L"IBM", L"BIM");
    EXPECT_TRUE(sm.isEligibleForUndo());
    EXPECT_EQ(sm.getLastOriginal(), L"IBM");
    EXPECT_EQ(sm.getLastCorrected(), L"BIM");

    sm.onOtherKey();
    EXPECT_FALSE(sm.isEligibleForUndo());
}

TEST(UndoStateMachine, SuppressesForRestOfSessionAfterSecondUndoOfSameWord) {
    UndoStateMachine sm;

    // First undo: single-occurrence suppression, cleared on manual edit
    EXPECT_FALSE(sm.onWordCorrected(L"myterm", L"my term").suppressed);
    EXPECT_EQ(sm.onBackspace().type, UndoAction::RevertCorrection);
    sm.onOtherKey();

    // Second undo of the same word in the same session
    EXPECT_FALSE(sm.onWordCorrected(L"myterm", L"my term").suppressed);
    EXPECT_EQ(sm.onBackspace().type, UndoAction::RevertCorrection);
    sm.onOtherKey();

    // Third attempt in same session is automatically suppressed (case-insensitive)
    EXPECT_TRUE(sm.onWordCorrected(L"myterm", L"my term").suppressed);
    EXPECT_TRUE(sm.onWordCorrected(L"MyTerm", L"My term").suppressed);

    // Resetting the session clears learned suppressions
    sm.reset();
    EXPECT_FALSE(sm.onWordCorrected(L"myterm", L"my term").suppressed);
}
