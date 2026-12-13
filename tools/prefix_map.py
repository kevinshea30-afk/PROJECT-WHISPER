# PlatformIO pre-build script: strip local build paths from the firmware.
# __FILE__ strings (used in framework log/assert messages) would otherwise embed the builder's home directory
# and project path in the binary. Maps them to neutral prefixes so release images are reproducible and private.
Import("env")  # noqa: F821  (provided by PlatformIO/SCons)

core_dir = env.subst("$PROJECT_CORE_DIR")      # e.g. ~/.platformio
project_dir = env.subst("$PROJECT_DIR")
flags = [
    "-ffile-prefix-map=%s=/pio" % core_dir,
    "-ffile-prefix-map=%s=." % project_dir,
]
env.Append(CCFLAGS=flags, ASFLAGS=flags)
