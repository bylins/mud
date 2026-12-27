project('crypt', 'c', version : '1502168189')

sources = files('crypt3.c')
crypt_inc = include_directories('.')

crypt_lib = static_library('crypt',
  sources,
  include_directories : crypt_inc,
  install : false,
)

crypt_dep = declare_dependency(
  link_with : crypt_lib,
  include_directories : crypt_inc,
)
