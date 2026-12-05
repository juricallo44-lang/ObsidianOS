# Name the build outputs PocketlumeOS.bin / PocketlumeOS.factory.bin / PocketlumeOS.elf
# instead of the default "firmware".
Import("env")

env.Replace(PROGNAME="PocketlumeOS")
