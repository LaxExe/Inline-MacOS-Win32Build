#!/usr/bin/env bash
# ==============================================================================
# Fetch bundled on-device language model and llama.cpp runtime for Inline
# ==============================================================================
set -e

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MODELS_DIR="$ROOT_DIR/third_party/models"
LLAMA_DIR="$ROOT_DIR/third_party/llama.cpp"

mkdir -p "$MODELS_DIR"

# 1. Fetch llama.cpp at a pinned commit, so every platform and every release runs identical inference code
LLAMA_COMMIT="5047748f114564fcf271e6a648f60e2d2eae6264"
if [ ! -f "$LLAMA_DIR/CMakeLists.txt" ]; then
    echo "[fetch_model] Fetching llama.cpp ${LLAMA_COMMIT:0:12}..."
    mkdir -p "$LLAMA_DIR"
    git -C "$LLAMA_DIR" init -q
    git -C "$LLAMA_DIR" fetch -q --depth 1 https://github.com/ggml-org/llama.cpp.git "$LLAMA_COMMIT"
    git -C "$LLAMA_DIR" checkout -q FETCH_HEAD
else
    echo "[fetch_model] llama.cpp already present."
fi

# 2. Fetch SmolLM2-135M GGUF (primary bundled model)
MODEL_135M="$MODELS_DIR/smollm2-135m.gguf"
if [ ! -s "$MODEL_135M" ]; then
    echo "[fetch_model] Downloading SmolLM2-135M GGUF..."
    if ! curl -fL --retry 3 -o "$MODEL_135M" \
        "https://huggingface.co/bartowski/SmolLM2-135M-Instruct-GGUF/resolve/main/SmolLM2-135M-Instruct-Q8_0.gguf"; then
        curl -fL --retry 3 -o "$MODEL_135M" \
            "https://huggingface.co/HuggingFaceTB/SmolLM2-135M-Instruct-GGUF/resolve/main/smollm2-135m-instruct-q8_0.gguf"
    fi
else
    echo "[fetch_model] SmolLM2-135M GGUF already cached."
fi

# 3. Optional: Fetch SmolLM2-360M GGUF when --benchmark is passed
if [ "${1:-}" = "--benchmark" ]; then
    MODEL_360M="$MODELS_DIR/smollm2-360m.gguf"
    if [ ! -s "$MODEL_360M" ]; then
        echo "[fetch_model] Downloading SmolLM2-360M GGUF for benchmark..."
        if ! curl -fL --retry 3 -o "$MODEL_360M" \
            "https://huggingface.co/bartowski/SmolLM2-360M-Instruct-GGUF/resolve/main/SmolLM2-360M-Instruct-Q4_K_M.gguf"; then
            curl -fL --retry 3 -o "$MODEL_360M" \
                "https://huggingface.co/HuggingFaceTB/SmolLM2-360M-Instruct-GGUF/resolve/main/smollm2-360m-instruct-q8_0.gguf"
        fi
    else
        echo "[fetch_model] SmolLM2-360M GGUF already cached."
    fi
fi

# 4. Refuse to ship anything but the exact model we tested
MODEL_SHA="5a1395716f7913741cc51d98581b9b1228d80987a9f7d3664106742eb06bba83"
if command -v shasum >/dev/null; then ACTUAL=$(shasum -a 256 "$MODEL_135M" | awk '{print $1}'); else ACTUAL=$(sha256sum "$MODEL_135M" | awk '{print $1}'); fi
if [ "$ACTUAL" != "$MODEL_SHA" ]; then
    echo "[fetch_model] Checksum mismatch for $MODEL_135M: $ACTUAL" >&2
    exit 1
fi
echo "$ACTUAL" > "$MODELS_DIR/model.sha256"
echo "[fetch_model] Ready. Model SHA-256 verified."
