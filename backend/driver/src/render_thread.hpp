#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>

namespace dx11z
{
    // The renderer's own thread ([Dx11] VrRenderThread, default 1). Every driver entry point runs there, in the game's
    // order: the calls the game needs nothing back from (states, bound textures, draws, the observer's per-frame
    // settings) are copied into a ring and the game thread goes on with its frame; the others wait for their turn and
    // their result. All driver code (the consumer and XR with it) runs on that one thread, so its thread checks and its
    // single-threaded state stay as they were; only what the game passes by pointer must be copied when it is queued.
    class RenderThread
    {
    public:
        static RenderThread & Get()
        {
            static RenderThread instance;
            return instance;
        }

        // Whether this call goes through the ring: the first call decides (and starts the thread); calls made on the
        // render thread itself (nested) run directly.
        bool Active()
        {
            if (m_State.load( std::memory_order_acquire ) == 0) Start();
            return m_State.load( std::memory_order_relaxed ) == 2 && ::GetCurrentThreadId() != m_WorkerId;
        }

        // f(data) later on the render thread; data is a copy of bytes (null when none).
        template <class F> void Post( F && f, const void * data = nullptr, std::size_t bytes = 0 )
        {
            using Fn = std::decay_t<F>;
            const std::size_t head = sizeof( Record ), body = Align( sizeof( Fn ) ), size = head + body + Align( bytes );
            AcquireSRWLockExclusive( &m_Lock );
            auto * record = static_cast<Record *>( Reserve( size ) );
            new (reinterpret_cast<std::uint8_t *>( record ) + head) Fn( std::forward<F>( f ) );
            if (bytes) std::memcpy( reinterpret_cast<std::uint8_t *>( record ) + head + body, data, bytes );
            record->size = static_cast<std::uint32_t>( size );
            record->data = bytes ? static_cast<std::uint32_t>( head + body ) : 0;
            record->run = &Thunk<Fn>;
            Commit( size );
            ReleaseSRWLockExclusive( &m_Lock );
        }

        // f() on the render thread now (after everything queued before it); its result.
        template <class F> auto Call( F && f ) -> decltype( f() )
        {
            using R = decltype( f() );
            Waiter waiter;
            if constexpr (std::is_void_v<R>)
            {
                Post( [&f, &waiter]( const std::uint8_t * ) { f(); waiter.Done(); } );
                waiter.Wait();
            }
            else
            {
                alignas( R ) unsigned char slot[sizeof( R )];
                Post( [&f, &waiter, &slot]( const std::uint8_t * ) { new (slot) R( f() ); waiter.Done(); } );
                waiter.Wait();
                R & r = *std::launder( reinterpret_cast<R *>( slot ) );
                R out( std::move( r ) );
                r.~R();
                return out;
            }
        }

        DWORD WorkerId() const { return m_WorkerId; }
        // QPC ticks the render thread spent waiting for work (read on the render thread: the frame trace).
        std::int64_t IdleTicks() const { return m_IdleTicks; }

    private:
        struct alignas( 16 ) Record
        {
            std::uint32_t size;
            std::uint32_t data;           // offset of the copied bytes, 0: none
            void ( *run )( Record * );    // null: the rest of the ring is unused (wrap)
        };
        static constexpr std::size_t Capacity = std::size_t( 64 ) << 20;
        static constexpr std::size_t Align( std::size_t n ) { return (n + 15) & ~std::size_t( 15 ); }

        template <class Fn> static void Thunk( Record * record )
        {
            auto * bytes = reinterpret_cast<std::uint8_t *>( record );
            auto * fn = reinterpret_cast<Fn *>( bytes + sizeof( Record ) );
            try { (*fn)( record->data ? bytes + record->data : nullptr ); } catch (...) {}
            fn->~Fn();
        }

        // A caller waiting for its Call: spins briefly (most calls come back within microseconds), then sleeps on
        // the thread's event (XR waits, ~ms). The render thread signals after done, always.
        struct Waiter
        {
            std::atomic<int> done{ 0 };
            HANDLE event = Event();
            void Done() { const HANDLE e = event; done.store( 1, std::memory_order_release ); ::SetEvent( e ); } // the waiter may be gone once done is seen
            void Wait()
            {
                for (int spin = 0; spin < 4000 && !done.load( std::memory_order_acquire ); ++spin) YieldProcessor();
                while (!done.load( std::memory_order_acquire )) ::WaitForSingleObject( event, INFINITE );
            }
            static HANDLE Event()
            {
                thread_local HANDLE own = ::CreateEventA( nullptr, FALSE, FALSE, nullptr );
                return own;
            }
        };

        void * Reserve( std::size_t size )
        {
            std::size_t at = std::size_t( m_Write % Capacity );
            if (at + size > Capacity)
            {
                WaitSpace( Capacity - at + size );
                auto * wrap = reinterpret_cast<Record *>( m_Ring + at );
                wrap->size = static_cast<std::uint32_t>( Capacity - at );
                wrap->data = 0;
                wrap->run = nullptr;
                Commit( Capacity - at );
                at = 0;
            }
            else WaitSpace( size );
            return m_Ring + at;
        }

        void WaitSpace( std::size_t size )
        {
            while (m_Write + size - m_Tail.load( std::memory_order_acquire ) > Capacity) { Wake(); ::SwitchToThread(); }
        }

        void Commit( std::size_t size )
        {
            m_Write += size;
            m_Head.store( m_Write ); // seq_cst with the worker's sleep flag: no lost wake-up
            Wake();
        }

        void Wake()
        {
            if (m_Sleeping.load() && m_Sleeping.exchange( false )) ::SetEvent( m_WakeEvent );
        }

        static DWORD WINAPI Main( void * self )
        {
            static_cast<RenderThread *>( self )->Loop();
            return 0;
        }

        void Loop()
        {
            std::uint64_t tail = 0;
            for (;;)
            {
                const std::uint64_t head = m_Head.load( std::memory_order_acquire );
                if (tail != head)
                {
                    while (tail != head)
                    {
                        auto * record = reinterpret_cast<Record *>( m_Ring + std::size_t( tail % Capacity ) );
                        const std::uint32_t size = record->size;
                        if (record->run) record->run( record );
                        tail += size;
                        m_Tail.store( tail, std::memory_order_release );
                    }
                    continue;
                }
                // Idle: the game thread posts every few microseconds while it builds a frame, so spin a little first.
                LARGE_INTEGER idle0, idle1;
                ::QueryPerformanceCounter( &idle0 );
                struct Idle { std::int64_t & sum; const LARGE_INTEGER & t0; LARGE_INTEGER & t1; ~Idle() { ::QueryPerformanceCounter( &t1 ); sum += t1.QuadPart - t0.QuadPart; } } idle{ m_IdleTicks, idle0, idle1 };
                bool more = false;
                for (int spin = 0; spin < 2000 && !more; ++spin) { YieldProcessor(); more = m_Head.load( std::memory_order_acquire ) != tail; }
                if (more) continue;
                m_Sleeping.store( true );
                if (m_Head.load() != tail) { m_Sleeping.store( false ); continue; }
                ::WaitForSingleObject( m_WakeEvent, INFINITE );
            }
        }

        void Start();

        std::atomic<int> m_State{ 0 };        // 0 undecided, 1 off, 2 on
        DWORD m_WorkerId = 0;
        SRWLOCK m_Lock = SRWLOCK_INIT;
        std::uint8_t * m_Ring = nullptr;
        std::uint64_t m_Write = 0;            // producer side (under m_Lock)
        std::atomic<std::uint64_t> m_Head{ 0 }, m_Tail{ 0 };
        std::atomic<bool> m_Sleeping{ false };
        std::int64_t m_IdleTicks = 0;
        HANDLE m_WakeEvent = nullptr;
    };
}
