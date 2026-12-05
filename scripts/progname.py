# Name the build outputs ObsidianOS.bin / ObsidianOS.factory.bin / ObsidianOS.elf
# instead of the default "firmware".
Import("env")

env.Replace(PROGNAME="ObsidianOS")
