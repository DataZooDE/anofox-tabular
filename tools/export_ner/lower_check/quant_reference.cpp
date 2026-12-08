// Use the pinned ggml reference implementation, never an approximate Python port.
#include "ggml-quants.h"
#include "anofox_ggml_adapter/ggml_lower.hpp"
#include <cstring>
#include <cstddef>
#include <cstdint>
extern "C" size_t ner_q6_bytes(size_t count) {
    return count % QK_K ? 0 : count / QK_K * sizeof(block_q6_K);
}
extern "C" int ner_q6_roundtrip(const float *input, float *output, size_t count) {
    if (!input || !output || !count || count % QK_K) return 1;
    block_q6_K block;
    for (size_t i = 0; i < count; i += QK_K) {
        quantize_row_q6_K_ref(input + i, &block, QK_K);
        dequantize_row_q6_K(&block, output + i, QK_K);
    }
    return 0;
}

// Catch exceptions at the C ABI boundary. The adapter checks dimensions and finite ranges.
extern "C" int ner_q6_pack(const float *input, size_t rows, size_t columns, uint8_t *output, size_t size) {
    if (!input || !output) return 1;
    try {
        const auto packed = anofox::ggml_adapter::QuantizeQ6_K(input, rows, columns);
        if (packed.size() != size) return 1;
        std::memcpy(output, packed.data(), size);
        return 0;
    } catch (...) {
        return 1;
    }
}
