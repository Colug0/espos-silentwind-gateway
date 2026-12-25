# SPDX-FileCopyrightText: 2026 Thomas Christoffel
# SPDX-License-Identifier: Apache-2.0
#
# The controller's frame codec. No ESP-IDF dependency: test/host builds the
# same source with gcc.
idf_component_register(
    SRCS src/silentwind_proto.c src/silentwind_delta.c
    INCLUDE_DIRS include)
