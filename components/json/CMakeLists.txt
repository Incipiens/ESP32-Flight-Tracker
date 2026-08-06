# Compatibility alias for components that still use IDF's pre-6.0 `json` name.
# Required by managed_components/tuanpmt__esp_wifi_manager (its REQUIRES lists
# `json`); deleting this component breaks the configure step. Remove only if
# that dependency drops the legacy name.
idf_component_register(REQUIRES espressif__cjson)
