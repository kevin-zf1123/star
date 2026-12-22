#pragma once
#include <array>
#include <cstddef>
#include <vector>

namespace retas {
// Keep the first records inline so ordinary captures can observe source fields
// before any allocation callback. Large captures grow contiguously for sorting.
template <class T, std::size_t Inline> class WitnessBuffer {
    std::array<T, Inline> local_{};
    std::vector<T> extended_;
    std::size_t used_{};

public:
    void push_back(const T& value) {
        if (used_ < Inline) {
            local_[used_] = value;
        } else {
            if (used_ == Inline)
                extended_.assign(local_.begin(), local_.end());
            extended_.push_back(value);
        }
        ++used_;
    }
    T* begin() { return extended_.empty() ? local_.data() : extended_.data(); }
    T* end() { return begin() + used_; }
    const T& operator[](std::size_t index) { return begin()[index]; }
};
}  // namespace retas
