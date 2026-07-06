project(
  'nvme-lab',
  'cpp',
  version: '0.1.0',
  default_options: [
    'cpp_std=c++23',
    'warning_level=2',  # -Wall -Wextra; bump to 3 for -Wpedantic
  ],
)

# Shared library code common to all labs, built once and linked by each lab.
nvmelab_inc = include_directories('src')
nvmelab_dep = declare_dependency(
  include_directories: nvmelab_inc,
)

# Labs — one executable each. Add new labs to this list.
labs = [
  'hello-nvme',
]
foreach lab : labs
  # Link each lab fully static: a self-contained binary that depends only on the
  # kernel syscall ABI, not on the target's libc/libstdc++ versions. Decouples the
  # host build from the guest runtime and suits the appliance direction. glibc static
  # is fine here — the driver does no NSS/DNS/locale work that needs runtime modules.
  executable(lab, files('labs' / lab + '.cpp'), dependencies: nvmelab_dep,
             link_args: ['-static'])
endforeach
