#include <Clients/JoltHairJoltRuntime.h>

#include <Clients/JoltHairAllocator.h>

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Physics/Hair/RegisterHair.h>

namespace JoltHair
{
    bool JoltHairJoltRuntime::s_installed = false;

    void JoltHairJoltRuntime::EnsureInstalled()
    {
        if (s_installed)
        {
            return;
        }
        s_installed = true;

        // Registration allocates, so the hooks have to be in first. Install is
        // idempotent, and calling it here means this class is safe to use on its own
        // rather than only after a module constructor has run.
        JoltHairAllocator::Install();

        // Only if this module has not got one already. Nothing else in this module
        // creates it today, but replacing a live factory would strand every type
        // registered in the old one.
        if (JPH::Factory::sInstance == nullptr)
        {
            JPH::Factory::sInstance = new JPH::Factory();
        }

        // RegisterHair's own header says to call it after RegisterTypes, and the hair
        // types derive from base types that registers.
        JPH::RegisterTypes();
        JPH::RegisterHair();
    }

    void JoltHairJoltRuntime::Shutdown()
    {
        if (!s_installed)
        {
            return;
        }
        s_installed = false;

        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
} // namespace JoltHair
