#pragma once

#include "Serialization/MemoryWriter.h"

class FMemoryReader : public FArchive {
public:
    explicit FMemoryReader(const TArray<uint8>& in) : bytes_(in), pos_(0) {}
    bool IsLoading() const override { return true; }
    void Serialize(void* data, int64 length) override {
        if (bError || length < 0 || pos_ + length > bytes_.Num()) {
            SetError();
            if (data && length > 0) FMemory::Memzero(data, static_cast<std::size_t>(length));
            return;
        }
        if (length > 0) {
            FMemory::Memcpy(data, bytes_.GetData() + pos_, static_cast<std::size_t>(length));
            pos_ += length;
        }
    }

private:
    const TArray<uint8>& bytes_;
    int64 pos_ = 0;
};
