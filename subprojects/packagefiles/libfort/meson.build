project('libfort', 'c',
    version: '0.5.2',
    license: 'MIT'
)

cc = meson.get_compiler('c')
fort_args = []

if cc.has_argument('-Wno-missing-field-initializers')
    fort_args += '-Wno-missing-field-initializers'
endif

if not get_option('fort_wchar')
    fort_args += '-DFT_CONGIG_DISABLE_WCHAR'
endif

if not get_option('fort_utf8')
    fort_args += '-DFT_CONGIG_DISABLE_UTF8'
endif

if get_option('fort_test')
    fort_args += '-DFT_TEST_BUILD=1'
endif

fort_lib = static_library('fort',
    'lib/fort.c',
    c_args: fort_args,
    include_directories: include_directories('lib')
)

fort_dep = declare_dependency(
    link_with: fort_lib,
    include_directories: include_directories('lib')
)
