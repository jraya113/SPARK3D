#pragma once

#include <cstddef>
#include <memory>
#include <utility>

namespace spark3d::document {

/// A list that its copies share until one of them changes it. Each undo step keeps every body of the document, and most
/// steps leave the names of nearly all faces and edges alone. Copies on other threads can be read and changed freely.
/// Private to core/document.
template <typename T>
class Shared {
public:
    Shared() = default;
    Shared(T value) : value_(std::make_shared<const T>(std::move(value))) {}

    [[nodiscard]] const T& Get() const {
        static const T kEmpty{};
        return value_ ? *value_ : kEmpty;
    }
    operator const T&() const { return Get(); }

    [[nodiscard]] auto begin() const { return Get().begin(); }
    [[nodiscard]] auto end() const { return Get().end(); }
    [[nodiscard]] std::size_t size() const { return Get().size(); }
    [[nodiscard]] bool empty() const { return Get().empty(); }
    [[nodiscard]] const auto& operator[](std::size_t index) const { return Get()[index]; }

    /// Calls `change` with a list of its own, which then takes the place of the shared one. When `change` throws, all
    /// stays as it was.
    template <typename Change>
    void Edit(Change&& change) {
        auto own = std::make_shared<T>(Get());
        std::forward<Change>(change)(*own);
        value_ = std::move(own);
    }

private:
    std::shared_ptr<const T> value_; // Null while it is empty
};

/// Changes two of them in one step, such as the faces of a body and the IDs that it has used.
template <typename First, typename Second, typename Change>
void EditBoth(Shared<First>& first, Shared<Second>& second, Change&& change) {
    first.Edit([&](First& ownFirst) { second.Edit([&](Second& ownSecond) { change(ownFirst, ownSecond); }); });
}

} // namespace spark3d::document
