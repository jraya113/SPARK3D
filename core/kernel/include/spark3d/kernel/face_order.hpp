#pragma once

namespace spark3d::kernel {

/// While one that is on exists, offsets on this thread list their faces in the order of the library, as older versions of
/// SPARK3D did, and not in the steady order of steady_order.hpp. The names of faces come from that order, so a document of
/// an older version needs it: its later features would be on other faces otherwise.
class LibraryFaceOrder {
public:
    explicit LibraryFaceOrder(bool isOn);
    ~LibraryFaceOrder();
    LibraryFaceOrder(const LibraryFaceOrder&) = delete;
    LibraryFaceOrder& operator=(const LibraryFaceOrder&) = delete;

    [[nodiscard]] static bool IsOn() noexcept;

private:
    bool before_;
};

} // namespace spark3d::kernel
