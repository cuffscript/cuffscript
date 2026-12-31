#pragma once

// Counted references to what a value holds: a text, a list, a map, an object, a pattern, a match, a class.
//
// The count is inside the object and is an ordinary number. An engine and its values are used by one thread at a time
// (docs/reference/cpp-api.md), so a count that threads could share, as std::shared_ptr's is, would only cost: on Windows
// some thirty nanoseconds for every copy of a value. A Ref is one pointer, and a value with it two words.

#include "Attributes.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace cuff
{

    // What can be referred to begins with its count. A copy is another object, which nothing refers to yet and which can be
    // changed.
    struct Counted
    {
        mutable uint32_t refs = 0;
        mutable bool hostHeld = false; // a host made it with std::make_shared (see HostShared)
        bool constant = false;         // a list, map or object that belongs to a constant: nothing may change it (setConstant)

        Counted() noexcept = default;
        Counted(const Counted &) noexcept {}
        Counted &operator=(const Counted &) noexcept { return *this; }
    };

    // A host makes a list or a map with std::make_shared and may keep that pointer beside the value it makes from it.
    // While any value refers to such an object, its shared_ptr is kept here, and the last value to go lets it go.
    class HostShared
    {
    public:
        static void keep(const Counted &object, std::shared_ptr<const void> owner)
        {
            std::lock_guard<std::mutex> guard(lock());
            table().emplace(&object, std::move(owner));
            object.hostHeld = true;
        }

        static std::shared_ptr<const void> owner(const Counted &object)
        {
            std::lock_guard<std::mutex> guard(lock());
            const auto it = table().find(&object);
            return it == table().end() ? nullptr : it->second;
        }

        // How many pointers of the host's own there are.
        static long outside(const Counted &object) { return owner(object).use_count() - 2; } // the table's and this one

        CUFF_COLD static void letGo(const Counted &object) noexcept
        {
            std::shared_ptr<const void> last;
            {
                std::lock_guard<std::mutex> guard(lock());
                const auto it = table().find(&object);
                if (it == table().end())
                    return;
                last = std::move(it->second);
                table().erase(it);
                object.hostHeld = false;
            }
        }

    private:
        // Never destroyed: a value in a host's static variable may outlive any order of destruction.
        static std::mutex &lock()
        {
            static std::mutex *const m = new std::mutex;
            return *m;
        }
        static std::unordered_map<const Counted *, std::shared_ptr<const void>> &table()
        {
            static auto *const t = new std::unordered_map<const Counted *, std::shared_ptr<const void>>;
            return *t;
        }
    };

    template <typename T>
    class Ref
    {
    public:
        Ref() noexcept : p_(nullptr) {}
        Ref(std::nullptr_t) noexcept : p_(nullptr) {}
        explicit Ref(T *p) noexcept : p_(p)
        {
            if (p_)
                ++p_->refs;
        }
        Ref(const Ref &o) noexcept : Ref(o.p_) {}
        Ref(Ref &&o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
        template <typename U, typename = std::enable_if_t<std::is_convertible<U *, T *>::value>>
        Ref(const Ref<U> &o) noexcept : Ref(o.get())
        {
        }
        ~Ref()
        {
            if (p_ && --p_->refs == 0)
                dispose(p_);
        }

        Ref &operator=(Ref o) noexcept
        {
            std::swap(p_, o.p_);
            return *this;
        }

        T *get() const noexcept { return p_; }
        T &operator*() const noexcept { return *p_; }
        T *operator->() const noexcept { return p_; }
        explicit operator bool() const noexcept { return p_ != nullptr; }

        long use_count() const
        {
            return p_ ? static_cast<long>(p_->refs) + (CUFF_UNLIKELY(p_->hostHeld) ? HostShared::outside(*p_) : 0) : 0;
        }

        // For a host that wants a pointer it can keep, which counts as one reference.
        operator std::shared_ptr<T>() const
        {
            if (!p_)
                return nullptr;
            if (p_->hostHeld)
                return std::shared_ptr<T>(HostShared::owner(*p_), p_);
            return std::shared_ptr<T>(p_, [kept = *this](T *) mutable { kept = nullptr; });
        }

        friend bool operator==(const Ref &a, const Ref &b) noexcept { return a.p_ == b.p_; }
        friend bool operator!=(const Ref &a, const Ref &b) noexcept { return a.p_ != b.p_; }
        friend bool operator==(const Ref &a, std::nullptr_t) noexcept { return !a.p_; }
        friend bool operator!=(const Ref &a, std::nullptr_t) noexcept { return a.p_ != nullptr; }

        static void dispose(T *p) noexcept
        {
            if (CUFF_UNLIKELY(p->hostHeld))
                HostShared::letGo(*p);
            else
                delete p;
        }

        // The same object as `p` holds. One that no value has referred to yet is the host's; one that the engine
        // made (the host got `p` from a value) is counted as any other.
        static Ref adopt(std::shared_ptr<T> p)
        {
            Ref r(p.get());
            if (r && r->refs == 1 && !r->hostHeld)
                HostShared::keep(*r, std::move(p));
            return r;
        }

    private:
        T *p_;
    };

    template <typename T, typename... Args>
    Ref<std::remove_const_t<T>> makeRef(Args &&...args)
    {
        return Ref<std::remove_const_t<T>>(new std::remove_const_t<T>(std::forward<Args>(args)...));
    }

}
