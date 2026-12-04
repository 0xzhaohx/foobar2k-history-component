#include "stdafx.h"

#include <ui_extension.h>

// The Columns UI SDK defines these class GUIDs in its own .cpp files, which this
// component does not compile. They are part of the published SDK ABI, so repeat the
// three constants we reference, copied from columns_ui-sdk e33a58ae (x64 branch).

const GUID uie::window::class_guid = {0x7e537dfd, 0x436a, 0x452e, {0x9f, 0x5d, 0x8b, 0x5f, 0x60, 0xbb, 0x53, 0x47}};

const GUID cui::colours::manager::class_guid
    = {0x7e060bd9, 0xb835, 0x4a4c, {0xaa, 0xc5, 0xdd, 0xdb, 0x9e, 0x23, 0x86, 0x12}};

const GUID cui::fonts::manager::class_guid
    = {0x3e5a965d, 0xe161, 0x45b1, {0x98, 0xf9, 0xcf, 0xa1, 0x49, 0xd9, 0xea, 0x43}};
