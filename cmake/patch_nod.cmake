include(${CMAKE_CURRENT_LIST_DIR}/patch_file.cmake)

# many rips have no update partition any more, while the disc's partition table still names it
patch(nod/src/disc/reader.rs "            let key = header.ticket.decrypt_title_key()?;\n"
"            let key = match header.ticket.decrypt_title_key() {
                Ok(key) => key,
                Err(e) => {
                    warn!(\"Partition {group_idx}:{part_idx} left out: {e}\");
                    continue;
                }
            };\n")

# a damaged image can make nod panic, which would end the program: nod_guard runs a function that calls
# nod and returns false after a panic
file(READ nod-ffi/src/lib.rs text)
if(NOT text MATCHES "nod_guard")
  string(REPLACE "pub unsafe extern \"C\" fn" "pub unsafe extern \"C-unwind\" fn" text "${text}")
  string(APPEND text "
#[unsafe(no_mangle)]
pub unsafe extern \"C\" fn nod_guard(run: extern \"C-unwind\" fn(*mut c_void), data: *mut c_void) -> bool {
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| run(data))).is_ok()
}
")
  file(WRITE nod-ffi/src/lib.rs "${text}")
endif()
