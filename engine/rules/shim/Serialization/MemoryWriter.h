#pragma once

#include "CoreMinimal.h"

// Binary-compatible subset of UE FArchive / FMemoryWriter / FMemoryReader for WarlokRunSave.
// Wire format matches Unreal Engine exactly (little-endian scalars, 4-byte bool, signed-length FString).

class FArchive {
public:
    virtual ~FArchive() = default;
    virtual bool IsLoading() const = 0;
    bool IsSaving() const { return !IsLoading(); }
    bool IsError() const { return bError; }
    void SetError() { bError = true; }

    virtual void Serialize(void* data, int64 length) = 0;

    FArchive& operator<<(uint8& v)  { Serialize(&v, 1); return *this; }
    FArchive& operator<<(int32& v)  { Serialize(&v, 4); return *this; }
    FArchive& operator<<(uint32& v) { Serialize(&v, 4); return *this; }
    FArchive& operator<<(int64& v)  { Serialize(&v, 8); return *this; }
    FArchive& operator<<(uint64& v) { Serialize(&v, 8); return *this; }
    FArchive& operator<<(float& v)  { Serialize(&v, 4); return *this; }

    // UE FArchive serializes bool as a 32-bit uint32 (0 or 1)!
    FArchive& operator<<(bool& v) {
        uint32 raw = v ? 1u : 0u;
        Serialize(&raw, 4);
        if (IsLoading()) v = (raw != 0u);
        return *this;
    }

    // UE FArchive FString format:
    //   0        -> empty string
    //   +N (>0)  -> N bytes of ASCII/Latin-1 including trailing '\0'
    //   -N (<0)  -> N char16_t UTF-16LE code units including trailing u'\0'
    FArchive& operator<<(FString& s) {
        if (IsSaving()) {
            if (s.IsEmpty()) {
                int32 zero = 0;
                Serialize(&zero, 4);
                return *this;
            }
            bool ascii = true;
            for (TCHAR c : s) {
                if (c > 0x7F) { ascii = false; break; }
            }
            if (ascii) {
                int32 n = s.Len() + 1;
                Serialize(&n, 4);
                std::string bytes;
                bytes.reserve(static_cast<std::size_t>(n));
                for (TCHAR c : s) bytes.push_back(static_cast<char>(c));
                bytes.push_back('\0');
                Serialize(bytes.data(), n);
            } else {
                int32 n = -(s.Len() + 1);
                Serialize(&n, 4);
                std::u16string buf = s.Raw();
                buf.push_back(u'\0');
                Serialize(buf.data(), static_cast<int64>(buf.size() * 2));
            }
        } else {
            int32 save_num = 0;
            Serialize(&save_num, 4);
            if (IsError() || save_num == 0) {
                s.Empty();
                return *this;
            }
            const bool load_utf16 = save_num < 0;
            const int32 count = load_utf16 ? -save_num : save_num;
            if (count <= 0 || count > (1 << 20)) {
                SetError();
                s.Empty();
                return *this;
            }
            if (load_utf16) {
                std::u16string buf(static_cast<std::size_t>(count), u'\0');
                Serialize(buf.data(), static_cast<int64>(count) * 2);
                if (!IsError()) {
                    if (!buf.empty() && buf.back() == u'\0') buf.pop_back();
                    s = FString(std::move(buf));
                }
            } else {
                std::string buf(static_cast<std::size_t>(count), '\0');
                Serialize(buf.data(), count);
                if (!IsError()) {
                    if (!buf.empty() && buf.back() == '\0') buf.pop_back();
                    std::u16string u16;
                    u16.reserve(buf.size());
                    for (unsigned char c : buf) u16.push_back(static_cast<char16_t>(c));
                    s = FString(std::move(u16));
                }
            }
        }
        return *this;
    }

protected:
    bool bError = false;
};

class FMemoryWriter : public FArchive {
public:
    explicit FMemoryWriter(TArray<uint8>& out) : bytes_(out) {}
    bool IsLoading() const override { return false; }
    void Serialize(void* data, int64 length) override {
        if (length <= 0 || bError) return;
        const auto* src = static_cast<const uint8*>(data);
        bytes_.Append(src, static_cast<int32>(length));
    }

private:
    TArray<uint8>& bytes_;
};
