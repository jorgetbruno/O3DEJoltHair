#include <AzTest/GemTestEnvironment.h>
#include <AzFramework/Application/Application.h>

#include <Clients/JoltHairComponent.h>

namespace JoltHair
{
    //! AzFramework::Application rather than a rendering one: these tests cover the groom
    //! builder, which is pure CPU. Anything that needs the GPU cannot run here at all -
    //! there is no D3D12 device in a unit test process - so the component is registered
    //! only so its reflection is exercised.
    class JoltHairTestEnvironment : public AZ::Test::GemTestEnvironment
    {
    protected:
        AZ::ComponentApplication* CreateApplicationInstance() override
        {
            return aznew AzFramework::Application();
        }

        void AddGemsAndComponents() override
        {
            AddComponentDescriptors({ JoltHairComponent::CreateDescriptor() });
        }
    };
} // namespace JoltHair

AZ_UNIT_TEST_HOOK(new JoltHair::JoltHairTestEnvironment);
