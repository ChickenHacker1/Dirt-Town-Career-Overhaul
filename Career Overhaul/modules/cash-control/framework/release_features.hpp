#ifndef DT_FRAMEWORK_RELEASE_FEATURES_HPP
#define DT_FRAMEWORK_RELEASE_FEATURES_HPP

namespace framework::release_features {

// Keep map and save linking in development while releasing the single-map tooling.
inline constexpr bool linked_maps = false;

} // namespace framework::release_features

#endif
