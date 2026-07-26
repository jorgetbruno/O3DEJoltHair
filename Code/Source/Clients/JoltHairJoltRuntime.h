#pragma once

namespace JoltHair
{
    //! Installs the Jolt globals this module needs, beyond its allocation hooks.
    //!
    //! This is the second half of the problem JoltHairAllocator.h describes. Jolt is
    //! statically linked into every module that uses it, so *each module owns its own
    //! copy of Jolt's globals* - not just the five allocation function pointers, but
    //! `JPH::Factory::sInstance` too, and it also starts null.
    //!
    //! The JoltPhysics gem building a factory inside `JoltSystem` does nothing for this
    //! module: `JPH::RegisterHair()` resolves to this module's copy of
    //! `Factory::Register`, which dereferences this module's `sInstance`. Missing that
    //! is an access violation reading from a small address on the first tick after
    //! entering game mode, inside `Factory::Find`, which is a long way from anything
    //! that looks like hair.
    //!
    //! Two factories in one process is fine and is what statically linking Jolt per
    //! module means. Each holds the type registrations its own module made, and the
    //! only thing crossing the boundary here is a `JPH::PhysicsSystem*`, which is a
    //! plain pointer to an already-built object and needs no factory to use.
    class JoltHairJoltRuntime
    {
    public:
        //! Idempotent. Must be called before any Jolt type registration or
        //! serialization in this module - in practice, before `RegisterHair`.
        //! The allocation hooks must already be installed, since this allocates.
        static void EnsureInstalled();

        //! Unregisters this module's Jolt types and destroys its factory.
        //!
        //! Called from the module destructors, so this module's Jolt globals go while
        //! the AZ allocators they were taken from are still alive. Leaving them instead
        //! means they are released - if at all - during static destruction, after the
        //! allocator has gone; in a test process that is an abort with no message, and
        //! in a game it is a shutdown crash nobody can attribute to hair.
        //!
        //! Everything Jolt in this module must already be destroyed. The allocation
        //! hooks are deliberately *not* uninstalled - see JoltHairAllocator.h.
        static void Shutdown();

    private:
        static bool s_installed;
    };
} // namespace JoltHair
