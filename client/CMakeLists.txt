cmake_minimum_required(VERSION 3.16)
project(SupvanLabelPrototype VERSION 2.0.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 REQUIRED COMPONENTS Widgets PrintSupport Network)
find_package(ZLIB REQUIRED)
# QtPdf（2026-12-09 导入 PDF）：原版 ImportPDF 用 Aspose.Pdf 逐页渲染位图，
# 原型用 QPdfDocument 同口径还原；找不到则「导入PDF」菜单挂回提示桩。
find_package(Qt6 QUIET COMPONENTS Pdf)
add_executable(supvan
    src/main.cpp
    src/appicon.cpp
    src/mainwindow.cpp
    src/labelcanvas.cpp
    src/ribbon.cpp
    src/newlabeldialog.cpp
    src/theme.cpp
    src/papercatalog.cpp
    src/commandlang.cpp
    src/printbackend.cpp
    src/printsettingsdialog.cpp
    src/framecatalog.cpp
    src/seffile.cpp
    src/sefsave.cpp
    src/xlsxreader.cpp
    src/excelbinddialog.cpp
    src/symbolcatalog.cpp
    src/symboldialog.cpp
    src/barcode.cpp
    src/barcodedialog.cpp
    src/datetimedialog.cpp
    src/datasourcedialog.cpp
    src/markcatalog.cpp
    src/serialdialog.cpp
    src/markdialog.cpp
    src/tablepropertydialog.cpp
    src/arrangetextdialog.cpp
    src/cabledialog.cpp
    src/importdoc.cpp
    src/scriptsdialog.cpp
    src/templatestoragedialog.cpp
    src/chromaticprintdialog.cpp
    src/pagesettingsdialog.cpp
    src/pdfexport.cpp
    src/texteffects.cpp
)
target_link_libraries(supvan PRIVATE Qt6::Widgets Qt6::PrintSupport Qt6::Network ZLIB::ZLIB)

# QtPdf 找得到就链（导入 PDF = 原版 ImportPDF 口径：逐页位图 → 每页一个图片对象）。
if(TARGET Qt6::Pdf)
    target_link_libraries(supvan PRIVATE Qt6::Pdf)
    target_compile_definitions(supvan PRIVATE SUPVAN_HAVE_QTPDF=1)
    message(STATUS "Qt6::Pdf 已链接：导入PDF 可用")
else()
    message(WARNING "Qt6::Pdf 未找到：导入PDF 菜单挂提示桩（原版行为未还原）")
endif()

# 一维码编码器与原版同源：原版 ZintBarcodeGenerator.cs 直接调 libzint。
# 找得到就用（CODE39 2:1 宽窄比、CODE128 自动子集、EAN/UPC 校验位全跟原版），
# 找不到则退回内置 CODE39/CODE128（见 src/barcode.cpp）。
find_path(ZINT_INCLUDE_DIR NAMES zint.h)
find_library(ZINT_LIBRARY NAMES zint)
if(ZINT_INCLUDE_DIR AND ZINT_LIBRARY)
    message(STATUS "zint: ${ZINT_LIBRARY}（一维码全部九种）")
    target_include_directories(supvan PRIVATE ${ZINT_INCLUDE_DIR})
    target_link_libraries(supvan PRIVATE ${ZINT_LIBRARY})
    target_compile_definitions(supvan PRIVATE SUPVAN_HAVE_ZINT=1)
else()
    message(WARNING "zint 未找到：一维码只剩内置 CODE39/CODE128（3:1、仅 B 子集）")
endif()
include(GNUInstallDirs)
install(TARGETS supvan RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES papers.json DESTINATION ${CMAKE_INSTALL_DATADIR}/supvan)
# 直接 cmake --install 时也装到客户端实际查找 HID 助手的目录。
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/supvan-hid/supvan-hid")
    install(PROGRAMS supvan-hid/supvan-hid DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/supvan)
endif()
