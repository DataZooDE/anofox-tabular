// Use the pinned ggml reference implementation, never an approximate Python port.
#include "ggml-quants.h"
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
