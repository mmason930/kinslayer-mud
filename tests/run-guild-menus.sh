#!/bin/sh
# Plays through the GUILDS menus as several players, using the real game objects
# and a scratch MySQL database. Run inside the game image, after a normal build:
#
#   OBJDIR=/tmp/kinslayer-obj GUILD_TEST_DB_HOST=... GUILD_TEST_DB_USER=... \
#   GUILD_TEST_DB_PASSWORD=... GUILD_TEST_DB_NAME=... tests/run-guild-menus.sh
#
# The database must be one made for this test: every guild table, `users` and
# `comm` are emptied. It needs the seven guild tables (with the migration that
# adds guild.description), users(user_id, gold) and the comm table.
set -eu
cd "$(dirname "$0")/.."
: "${OBJDIR:?Set OBJDIR to the directory holding the game object files}"
guild_test_dir=$(mktemp -d)
trap 'rm -rf "$guild_test_dir"' EXIT HUP INT TERM
# The game's own main() must make way for the test's.
objcopy --redefine-sym main=kinslayer_main "$OBJDIR/comm.o" "$guild_test_dir/comm.o"
# Link exactly the objects the game links, as the Makefile lists them.
objects=$(printf 'print-objects: ; @echo $(OBJFILES)\n' | make -s -C src -f Makefile -f - OBJDIR="$OBJDIR" print-objects \
    | tr ' ' '\n' | grep -v "^$OBJDIR/comm.o\$")
${CXX:-g++} -ggdb3 -O1 -std=c++23 $(pkg-config --cflags mozjs-153) -c tests/guild-menus.cpp -o "$guild_test_dir/guild-menus.o"
# shellcheck disable=SC2086
${CXX:-g++} -o "$guild_test_dir/guild-menus" "$guild_test_dir/guild-menus.o" "$guild_test_dir/comm.o" $objects \
    -lsqlDatabase -lstdc++ -lboost_regex -lboost_filesystem $(pkg-config --libs mozjs-153) \
    -lmysqlclient -lcrypt -lssl -lcrypto -lpthread -ldl
${GUILD_TEST_RUNNER:-} "$guild_test_dir/guild-menus"
