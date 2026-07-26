#include <AzCore/Memory/SystemAllocator.h>
#include <AzCore/Module/Module.h>

#include <Clients/JoltHairAllocator.h>
#include <Clients/JoltHairComponent.h>
#include <Editor/EditorJoltHairComponent.h>

namespace JoltHair
{
    class JoltHairEditorModule : public AZ::Module
    {
    public:
        AZ_RTTI(JoltHairEditorModule, "{5D8A1F63-9C24-4E70-B3A8-1F6295C4D807}", AZ::Module);
        AZ_CLASS_ALLOCATOR(JoltHairEditorModule, AZ::SystemAllocator);

        JoltHairEditorModule()
        {
            // The editor module links its own copy of Jolt, so it needs its own hooks
            // installed just as the runtime module does - and it allocates immediately,
            // because the editor component builds a groom to preview. See
            // JoltHairAllocator.h.
            JoltHairAllocator::Install();

            m_descriptors.insert(
                m_descriptors.end(),
                {
                    // The runtime component stays registered so BuildGameEntity can spawn
                    // it and prefabs referencing it keep loading.
                    JoltHairComponent::CreateDescriptor(),
                    EditorJoltHairComponent::CreateDescriptor(),
                });
        }

        AZ::ComponentTypeList GetRequiredSystemComponents() const override
        {
            return AZ::ComponentTypeList();
        }
    };
} // namespace JoltHair

#if defined(O3DE_GEM_NAME)
AZ_DECLARE_MODULE_CLASS(AZ_JOIN(Gem_, AZ_JOIN(O3DE_GEM_NAME, _Editor)), JoltHair::JoltHairEditorModule)
#else
AZ_DECLARE_MODULE_CLASS(Gem_JoltHair_Editor, JoltHair::JoltHairEditorModule)
#endif
