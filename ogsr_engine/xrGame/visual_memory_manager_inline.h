////////////////////////////////////////////////////////////////////////////
//	Module 		: visual_memory_manager_inline.h
//	Created 	: 02.10.2001
//  Modified 	: 19.11.2003
//	Author		: Dmitriy Iassenev
//	Description : Visual memory manager inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

#ifndef KXR_ERASE_DESTROYED_DEFINED
#define KXR_ERASE_DESTROYED_DEFINED
// clang: deferred instantiation (the object type may be incomplete at this point)
template <typename C>
void kxr_erase_destroyed(C& c)
{
    c.erase(std::remove_if(c.begin(), c.end(), [](const auto& obj) { return obj.m_object->getDestroy(); }), c.end());
}
#endif

IC const CVisualMemoryManager::VISIBLES& CVisualMemoryManager::objects() const
{
    kxr_erase_destroyed(*m_objects);
    return *m_objects;
}

IC const CVisualMemoryManager::NOT_YET_VISIBLES& CVisualMemoryManager::not_yet_visible_objects() const { return (m_not_yet_visible_objects); }

IC void CVisualMemoryManager::set_squad_objects(VISIBLES* squad_objects)
{
    m_objects = squad_objects;
    if (!m_objects)
        m_not_yet_visible_objects.clear();
}

IC float CVisualMemoryManager::visibility_threshold() const { return (current_state().m_visibility_threshold); }

IC float CVisualMemoryManager::transparency_threshold() const { return (current_state().m_transparency_threshold); }

IC bool CVisualMemoryManager::enabled() const { return (m_enabled); }

IC void CVisualMemoryManager::enable(bool value) { m_enabled = value; }
