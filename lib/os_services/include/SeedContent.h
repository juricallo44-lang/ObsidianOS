// SeedContent — bundled first-boot content, all original or public domain:
// three books (Aesop retellings written for PocketlumeOS + an original story),
// sample notes, bookmarks, sample contacts, a generated WAV and generated
// BMP pictures. Each file is written only if it does not exist yet.
#pragma once

namespace SeedContent {
void writeAll();
int bookCount();
const char *bookFile(int idx);   // file name under /littlefs/books
} // namespace SeedContent
