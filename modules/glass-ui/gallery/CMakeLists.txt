qt_add_executable(GlassGallery main.cpp)
set_target_properties(GlassGallery PROPERTIES AUTOMOC ON)
target_compile_features(GlassGallery PRIVATE cxx_std_20)
target_link_libraries(GlassGallery PRIVATE GlassUi::GlassUi)
qt_add_qml_module(GlassGallery
    URI GlassGallery
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    QML_FILES Gallery.qml Wallpaper.qml ControlsPage.qml MaterialsPage.qml TablePage.qml TabPill.qml TabPlus.qml TabSet.qml TabSide.qml TabTrough.qml TabsPage.qml)
