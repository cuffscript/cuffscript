#pragma once

#include "Attributes.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace cuff
{

    // What a list keeps its items in: a std::vector, in use and in cost, but for removing. That moves the items on the shorter
    // side of the one removed, so that taking the first of a long list moves nothing, and a list can be used as a queue. The
    // room that is left in front is used again when the vector is full at its end.
    //
    // An item is moved to another place byte by byte, without a move constructor. T has to allow that: nothing may point to an
    // item, or into it.
    template <typename T>
    class ItemVector
    {
    public:
        using value_type = T;
        using size_type = size_t;
        using difference_type = std::ptrdiff_t;
        using reference = T &;
        using const_reference = const T &;
        using iterator = T *;
        using const_iterator = const T *;

        static_assert(std::is_nothrow_copy_constructible<T>::value && std::is_nothrow_destructible<T>::value, "making room is the only step that can fail");

        ItemVector() = default;
        ItemVector(std::initializer_list<T> items) : ItemVector(items.begin(), items.end()) {}
        template <typename It, typename = typename std::iterator_traits<It>::iterator_category>
        ItemVector(It first, It last)
        {
            insert(end(), first, last);
        }
        ItemVector(const ItemVector &o) : ItemVector(o.begin(), o.end()) {}
        ItemVector(ItemVector &&o) noexcept { swap(o); }
        ItemVector(const std::vector<T> &o) : ItemVector(o.begin(), o.end()) {}
        operator std::vector<T>() const { return std::vector<T>(begin(), end()); }

        ItemVector &operator=(const ItemVector &o)
        {
            if (this != &o)
                ItemVector(o).swap(*this);
            return *this;
        }
        ItemVector &operator=(ItemVector &&o) noexcept
        {
            ItemVector(std::move(o)).swap(*this);
            return *this;
        }
        ~ItemVector()
        {
            clear();
            release();
        }

        void swap(ItemVector &o) noexcept
        {
            std::swap(first_, o.first_);
            std::swap(size_, o.size_);
            std::swap(room_, o.room_);
            std::swap(gap_, o.gap_);
        }

        size_t size() const noexcept { return size_; }
        bool empty() const noexcept { return size_ == 0; }
        size_t capacity() const noexcept { return room_; }
        T *data() noexcept { return first_; }
        const T *data() const noexcept { return first_; }
        T &operator[](size_t i) noexcept { return first_[i]; }
        const T &operator[](size_t i) const noexcept { return first_[i]; }
        T &front() noexcept { return first_[0]; }
        const T &front() const noexcept { return first_[0]; }
        T &back() noexcept { return first_[size_ - 1]; }
        const T &back() const noexcept { return first_[size_ - 1]; }
        iterator begin() noexcept { return first_; }
        iterator end() noexcept { return first_ + size_; }
        const_iterator begin() const noexcept { return first_; }
        const_iterator end() const noexcept { return first_ + size_; }
        const_iterator cbegin() const noexcept { return first_; }
        const_iterator cend() const noexcept { return first_ + size_; }

        void reserve(size_t n)
        {
            if (n > room_)
                makeRoom(n);
        }

        template <typename... Args>
        T &emplace_back(Args &&...args)
        {
            if (CUFF_UNLIKELY(size_ == room_))
            {
                T item(std::forward<Args>(args)...); // it can be made from one of the items that are about to be moved
                grow(1);
                return *new (static_cast<void *>(first_ + size_++)) T(std::move(item));
            }
            T *at = new (static_cast<void *>(first_ + size_)) T(std::forward<Args>(args)...);
            ++size_;
            return *at;
        }
        void push_back(const T &item) { emplace_back(item); }
        void push_back(T &&item) { emplace_back(std::move(item)); }
        void pop_back() noexcept { first_[--size_].~T(); }

        void clear() noexcept
        {
            while (size_ != 0)
                pop_back();
        }

        template <typename It, typename = typename std::iterator_traits<It>::iterator_category>
        void assign(It first, It last)
        {
            clear();
            insert(end(), first, last);
        }

        void resize(size_t n)
        {
            while (size_ > n)
                pop_back();
            reserve(n);
            while (size_ < n)
                emplace_back();
        }

        // Puts the items of [from, to), which are not items of this vector, before `at`.
        template <typename It, typename = typename std::iterator_traits<It>::iterator_category>
        iterator insert(const_iterator at, It from, It to)
        {
            const size_t place = static_cast<size_t>(at - first_), n = static_cast<size_t>(std::distance(from, to));
            if (n > room_ - size_)
                grow(n);
            T *hole = first_ + place;
            if (n == 0)
                return hole;
            relocate(hole + n, hole, size_ - place);
            for (T *to_ = hole; from != to; ++from, ++to_)
                new (static_cast<void *>(to_)) T(*from);
            size_ += static_cast<uint32_t>(n);
            return hole;
        }
        iterator insert(const_iterator at, T item)
        {
            return insert(at, std::make_move_iterator(&item), std::make_move_iterator(&item + 1));
        }

        iterator erase(const_iterator at) { return erase(at, at + 1); }
        iterator erase(const_iterator from, const_iterator to)
        {
            const size_t place = static_cast<size_t>(from - first_), n = static_cast<size_t>(to - from), after = size_ - place - n;
            if (n == 0)
                return first_ + place;
            for (size_t k = 0; k < n; ++k)
                first_[place + k].~T();
            close(place, n, after);
            return first_ + place;
        }

    private:
        static void relocate(T *to, const T *from, size_t n) noexcept
        {
            if (n != 0)
                std::memmove(static_cast<void *>(to), static_cast<const void *>(from), n * sizeof(T));
        }

        void close(size_t before, size_t n, size_t after) noexcept
        {
            const uint32_t count = static_cast<uint32_t>(n);
            if (before < after)
            {
                relocate(first_ + n, first_, before);
                first_ += n;
                gap_ += count;
                room_ -= count;
            }
            else
                relocate(first_ + before, first_ + before + n, after);
            size_ -= count;
        }

        // Room for `more` items after the last.
        CUFF_NOINLINE void grow(size_t more)
        {
            const size_t need = size_ + more;
            // With half of the block free in front, the items go to its start: each has paid for that by one removed before it.
            if (gap_ >= size_ && need <= static_cast<size_t>(room_) + gap_)
            {
                T *start = first_ - gap_;
                relocate(start, first_, size_);
                first_ = start;
                room_ += gap_;
                gap_ = 0;
                return;
            }
            makeRoom(std::max<size_t>(need, static_cast<size_t>(size_) * 2));
        }

        void makeRoom(size_t n)
        {
            if (static_cast<uint32_t>(n) != n || n > SIZE_MAX / 2 / sizeof(T))
                throw std::length_error("list too large");
            T *block = static_cast<T *>(::operator new(n * sizeof(T)));
            relocate(block, first_, size_);
            release();
            first_ = block;
            room_ = static_cast<uint32_t>(n);
            gap_ = 0;
        }

        void release() noexcept
        {
            if (first_)
                ::operator delete(static_cast<void *>(first_ - gap_));
        }

        T *first_ = nullptr;
        uint32_t size_ = 0;
        uint32_t room_ = 0; // for items, from the first on
        uint32_t gap_ = 0;  // the room in front of the first
    };

}
