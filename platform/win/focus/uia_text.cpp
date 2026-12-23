#include "platform/win/focus/uia_text.h"

namespace {
template <typename T>
ComPtr<T> patternOf(IUIAutomationElement* el, PATTERNID id) {
    ComPtr<T> out;
    if (el) el->GetCurrentPatternAs(id, __uuidof(T), out.putVoid());
    return out;
}
std::wstring takeBstr(BSTR b) {
    std::wstring s = b ? std::wstring(b, SysStringLen(b)) : std::wstring();
    SysFreeString(b);
    return s;
}
} // namespace

bool UiaSession::open(DWORD timeoutMs) {
    if (automation) return true;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation),
                                automation.putVoid())) || !automation) {
        return false;
    }
    ComPtr<IUIAutomation2> v2;
    if (SUCCEEDED(automation->QueryInterface(__uuidof(IUIAutomation2), v2.putVoid())) && v2) {
        v2->put_ConnectionTimeout(timeoutMs);
        v2->put_TransactionTimeout(timeoutMs);
        v2->put_AutoSetFocus(FALSE);
    }
    if (SUCCEEDED(automation->CreateCacheRequest(focusCache.put())) && focusCache) {
        for (PROPERTYID p : {UIA_IsPasswordPropertyId, UIA_ControlTypePropertyId, UIA_ProcessIdPropertyId,
                             UIA_NativeWindowHandlePropertyId, UIA_BoundingRectanglePropertyId,
                             UIA_RuntimeIdPropertyId, UIA_IsTextPatternAvailablePropertyId,
                             UIA_IsValuePatternAvailablePropertyId}) {
            focusCache->AddProperty(p);
        }
    }
    return true;
}

ComPtr<IUIAutomationElement> UiaSession::focusedElement() {
    ComPtr<IUIAutomationElement> el;
    if (!automation) return el;
    if (focusCache) automation->GetFocusedElementBuildCache(focusCache.get(), el.put());
    return el;
}

std::wstring rangeText(IUIAutomationTextRange* range, int maxChars) {
    BSTR b = nullptr;
    if (!range || FAILED(range->GetText(maxChars, &b))) return {};
    return takeBstr(b);
}

ComPtr<IUIAutomationTextRange> caretRange(IUIAutomationElement* element, ComPtr<IUIAutomationTextPattern>& pattern,
                                          bool& hasSelection) {
    hasSelection = false;
    ComPtr<IUIAutomationTextRange> range;
    pattern = patternOf<IUIAutomationTextPattern>(element, UIA_TextPatternId);
    if (!pattern) return range;

    ComPtr<IUIAutomationTextRangeArray> selection;
    int count = 0;
    if (SUCCEEDED(pattern->GetSelection(selection.put())) && selection &&
        SUCCEEDED(selection->get_Length(&count)) && count > 0 &&
        SUCCEEDED(selection->GetElement(0, range.put())) && range) {
        int cmp = 0;
        if (SUCCEEDED(range->CompareEndpoints(TextPatternRangeEndpoint_Start, range.get(), TextPatternRangeEndpoint_End, &cmp)) &&
            cmp != 0) {
            hasSelection = true;
            range->MoveEndpointByRange(TextPatternRangeEndpoint_End, range.get(), TextPatternRangeEndpoint_Start);
        }
        return range;
    }

    // Some providers report no selection while the caret is simply blinking; TextPattern2 answers directly.
    ComPtr<IUIAutomationTextPattern2> v2 = patternOf<IUIAutomationTextPattern2>(element, UIA_TextPattern2Id);
    BOOL active = FALSE;
    range.reset();
    if (v2) v2->GetCaretRange(&active, range.put());
    return range;
}

TextBeforeCaret textBeforeCaret(IUIAutomationElement* element, int maxChars) {
    TextBeforeCaret out;
    ComPtr<IUIAutomationTextPattern> pattern;
    bool selected = false;
    ComPtr<IUIAutomationTextRange> caret = caretRange(element, pattern, selected);
    if (caret) {
        ComPtr<IUIAutomationTextRange> before;
        int moved = 0;
        if (SUCCEEDED(caret->Clone(before.put())) && before &&
            SUCCEEDED(before->MoveEndpointByUnit(TextPatternRangeEndpoint_Start, TextUnit_Character, -maxChars, &moved))) {
            out.known = true;
            out.truncated = moved <= -maxChars;
            out.text = rangeText(before.get(), maxChars * 2);
            // The range promised characters but the text came back empty: the provider is not telling us the truth.
            if (moved < 0 && out.text.empty()) out.known = false;
            return out;
        }
    }
    // No text pattern. An empty value still tells us exactly what is before the caret.
    ComPtr<IUIAutomationValuePattern> value = patternOf<IUIAutomationValuePattern>(element, UIA_ValuePatternId);
    BSTR b = nullptr;
    if (value && SUCCEEDED(value->get_CurrentValue(&b))) out.known = takeBstr(b).empty();
    return out;
}

std::wstring runtimeIdOf(IUIAutomationElement* element) {
    std::wstring id;
    SAFEARRAY* arr = nullptr;
    if (!element || FAILED(element->GetRuntimeId(&arr)) || !arr) return id;
    int* data = nullptr;
    LONG lo = 0, hi = -1;
    SafeArrayGetLBound(arr, 1, &lo);
    SafeArrayGetUBound(arr, 1, &hi);
    if (SUCCEEDED(SafeArrayAccessData(arr, reinterpret_cast<void**>(&data)))) {
        for (LONG i = 0; i <= hi - lo; ++i) id += std::to_wstring(data[i]) + L".";
        SafeArrayUnaccessData(arr);
    }
    SafeArrayDestroy(arr);
    return id;
}
