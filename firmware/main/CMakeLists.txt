idf_component_register(
    SRCS "main.cpp"
    PRIV_REQUIRES nvs_flash log keyra_io keyra_vault keyra_hid keyra_net keyra_api keyra_ble keyra_fido heap
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)

idf_build_get_property(keyra_name PROJECT_NAME)
if(keyra_name STREQUAL "keyra_tls")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE KEYRA_PROVISIONED=1)
endif()
