#pragma once

#include <type_traits>

namespace cuff
{

    // A piece of code handed to a function that runs it before it returns: a lambda by reference. A function template would be
    // compiled once more for every lambda, and a std::function would copy it.
    class CodeRef
    {
    public:
        template <typename F, std::enable_if_t<!std::is_same_v<std::decay_t<F>, CodeRef>, int> = 0>
        CodeRef(F &&code)
            : code_(const_cast<void *>(static_cast<const void *>(&code))),
              call_([](void *what) { (*static_cast<std::remove_reference_t<F> *>(what))(); })
        {
        }
        void operator()() const { call_(code_); }

    private:
        void *code_;
        void (*call_)(void *);
    };

}
