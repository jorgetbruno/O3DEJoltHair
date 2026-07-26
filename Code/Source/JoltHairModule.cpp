#include <AzCore/Memory/SystemAllocator.h>
#include <AzCore/Module/Module.h>

#include <Clients/JoltHairAllocator.h>
#include <Clients/JoltHairComponent.h>
#include <Clients/JoltHairJoltRuntime.h>

namespace JoltHair
{
    class JoltHairModule : public AZ::Module
    {
    public:
        AZ_RTTI(JoltHairModule, "{7C2E9B14-3A6D-4F58-8E01-B9D4C7A25F63}", AZ::Module);
        AZ_CLASS_ALLOCATOR(JoltHairModule, AZ::SystemAllocator);

        JoltHairModule()
        {
            // Before any Jolt code in this module runs: its allocation hooks are its own,
            // and start null. See JoltHairAllocator.h.
            JoltHairAllocator::Install();

            m_descriptors.insert(
                m_descriptors.end(),
                {
                    JoltHairComponent::CreateDescriptor(),
                });
        }

        ~JoltHairModule() override
        {
            // While the AZ allocators and Atom's device are both still up. Left to
            // static destruction instead, this module's Jolt globals are released after
            // the allocator they came from - a shutdown crash with nothing to attribute
            // it to. Reverse order of setup: GPU resources, then the Jolt globals.
            JoltHairComponent::ShutdownSharedComputeSystem();
            JoltHairJoltRuntime::Shutdown();
        }

        AZ::ComponentTypeList GetRequiredSystemComponents() const override
        {
            // Component driven: each hair component brings up the shared compute system
            // on first use, so there is nothing to keep running system-wide.
            return AZ::ComponentTypeList();
        }
    };
} // namespace JoltHair

#if defined(O3DE_GEM_NAME)
AZ_DECLARE_MODULE_CLASS(AZ_JOIN(Gem_, O3DE_GEM_NAME), JoltHair::JoltHairModule)
#else
AZ_DECLARE_MODULE_CLASS(Gem_JoltHair, JoltHair::JoltHairModule)
#endif
