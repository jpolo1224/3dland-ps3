#pragma once
const u16 *index_read(u32 at, u32 n, int wide, u32 *least, u32 *most);
void index_words(u32 *to, const u16 *from, u32 n);
void index_send(u16 *to, const u16 *from, u32 n, u32 least);
