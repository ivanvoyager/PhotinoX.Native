#pragma once

#include <cstddef>
#include <vector>

namespace PhotinoX::Native
{
    class Photino;
    class PhotinoApplication;

    // The windows the application knows about, together with the rules that belong to the list:
    // who may touch it, when a window leaves it, and when the last one leaving ends the run.
    // The application owns the collection and decides when the window list matters; the list
    // itself decides what a change to it means.
    class WindowCollection final
    {
      private:
        PhotinoApplication& application_;
        std::vector<Photino*> items_;

      public:
        explicit WindowCollection(PhotinoApplication& application) noexcept;

        WindowCollection(const WindowCollection&) = delete;
        WindowCollection& operator=(const WindowCollection&) = delete;

        bool Register(Photino* photino);
        void Unregister(Photino* photino) noexcept;
        bool Get(void** states, int* count) const;

        // Closing walks backwards, so the window created last is asked to close first.
        void CloseAll() noexcept;

        const std::vector<Photino*>& Items() const noexcept { return items_; }
        std::size_t Size() const noexcept { return items_.size(); }
        bool Empty() const noexcept { return items_.empty(); }
    };
} // namespace PhotinoX::Native
