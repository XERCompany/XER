#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace XER::MVE::detail {

// SentencePiece BPE tokenizer for multilingual CLIP text encoders of the
// XLM-Roberta family (sentence-transformers/clip-ViT-B-32-multilingual-v1
// and LAION multilingual variants). The .model file is parsed directly as
// protobuf wire format — no protobuf or sentencepiece dependency:
//   ModelProto:      pieces=1 (embedded), trainer_spec=2, normalizer_spec=3
//   SentencePiece:   piece=1 (string), score=2 (fixed32), type=3 (varint enum)
//   TrainerSpec:     model_type=3 (UNIGRAM=1,BPE=2), byte_fallback=35,
//                    unk_id=40, bos_id=41, eos_id=42, pad_id=43
//   NormalizerSpec:  precompiled_charsmap=2, add_dummy_prefix=3,
//                    remove_extra_whitespaces=4, escape_whitespaces=5
// Only BPE models are accepted; XLM-R vocabularies are trained with BPE.
// For BPE the piece order is the merge order and scores decrease with rank,
// so a higher score merges first, ties broken by piece ID order.
//
// LIMITATION: the precompiled_charsmap NFKC normalizer is not applied.
// Instead a light subset folds fullwidth ASCII variants and Unicode spaces,
// which covers Latin and Cyrillic search text in practice. Case is preserved:
// XLM-Roberta is cased, unlike the English byte-level CLIP tokenizer.
class SentencePieceTokenizer {
public:
    bool Load(const std::string& path, std::string* error);
    // Return unpadded IDs including the BOS and EOS markers.
    std::vector<int64_t> Encode(std::string_view text, size_t context, std::string* error) const;

    bool loaded() const { return bos_ >= 0; }
    // XLM-R pads with <pad>. Models without one fall back to EOS, matching
    // the zero-attention positions either way.
    int64_t pad_id() const { return pad_ >= 0 ? pad_ : eos_; }

private:
    // Merge priority key for one vocab piece; higher score wins.
    struct Piece {
        int64_t id;
        float score;
    };
    std::unordered_map<std::string, Piece> pieces_;
    std::unordered_map<uint32_t, int64_t> bytes_;  // byte value -> BYTE piece id
    int64_t unk_ = -1, bos_ = -1, eos_ = -1, pad_ = -1;
    bool add_dummy_prefix_ = true;
    bool remove_extra_whitespaces_ = true;
};

}  // namespace XER::MVE::detail
