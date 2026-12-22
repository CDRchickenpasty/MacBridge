/*
 * dyld_objc_sections.c — read-only ObjC section exposure for agent C and
 * generic section readout. Owned by agent B; included by dyld.c (unity build).
 *
 * Contract: handle_or_img is NULL for the main image, an mb_image_t * from
 * the image graph, or an mb_dyld_dlopen() handle (same pointer type).
 * mb_dyld_objc_sections returns MB_OK or a negative MB_ERR_* for an invalid
 * handle. Missing sections are not errors (NULL pointer, count 0).
 * Counts: classlist/selrefs/protolist are entry counts (section.size / 8);
 * cstring is a byte count from (__TEXT,__objc_methname).
 */
#ifndef MB_DYLD_OBJC_SECTIONS_C
#define MB_DYLD_OBJC_SECTIONS_C

static mb_dyld_node_t *dyld_node_for_image_ptr(const void *p) {
    for (size_t i = 0; i < g_dyld.nnodes; i++) {
        mb_dyld_node_t *n = g_dyld.nodes[i];
        if (n && (const void *)n->img == p) return n;
    }
    return NULL;
}

static mb_dyld_node_t *dyld_node_for_handle(void *handle) {
    if (!handle) return g_dyld.main_node;
    return dyld_node_for_image_ptr(handle);
}

/* Locate the mapped address of a section in node's parsed load commands. */
static int dyld_section_runtime(dyld_env_t *env, mb_dyld_node_t *node,
                                 mb_dyld_section_t *sec, void **data,
                                 size_t *size) {
    if (size) *size = 0;
    if (data) *data = NULL;
    if (!node || !node->img || !sec) return MB_ERR_FORMAT;
    if (sec->size == 0) return MB_OK;
    if (sec->addr > UINT64_MAX - node->slide) {
        dyld_seterr(env, MB_ERR_FORMAT, "\"%s\": section %s,%s address overflow",
                    node->resolved, sec->segname, sec->sectname);
        return MB_ERR_FORMAT;
    }
    uint64_t at = sec->addr + node->slide;
    if (sec->size > SIZE_MAX) {
        dyld_seterr(env, MB_ERR_FORMAT, "\"%s\": section %s,%s size too large",
                    node->resolved, sec->segname, sec->sectname);
        return MB_ERR_FORMAT;
    }
    if (!dyld_addr_mapped(node, at, (size_t)sec->size)) {
        dyld_seterr(env, MB_ERR_FORMAT,
                    "\"%s\": section %s,%s [0x%llx,+0x%llx) is not mapped",
                    node->resolved, sec->segname, sec->sectname,
                    (unsigned long long)at, (unsigned long long)sec->size);
        return MB_ERR_FORMAT;
    }
    if (data) *data = (void *)(uintptr_t)at;
    if (size) *size = (size_t)sec->size;
    return MB_OK;
}

static int dyld_fill_pointer_section(dyld_env_t *env, mb_dyld_node_t *node,
                                      const char *sect, void **out,
                                      size_t *count_out) {
    if (out) *out = NULL;
    if (count_out) *count_out = 0;
    mb_dyld_section_t *sec = dyld_lc_find_section_any(&node->lc, sect);
    if (!sec || sec->size == 0) return MB_OK;
    void *data = NULL;
    size_t size = 0;
    int rc = dyld_section_runtime(env, node, sec, &data, &size);
    if (rc != MB_OK) return rc;
    if (out) *out = data;
    if (count_out) *count_out = size / sizeof(void *);
    return MB_OK;
}

static int dyld_fill_cstring_section(dyld_env_t *env, mb_dyld_node_t *node,
                                      void **out, size_t *count_out) {
    if (out) *out = NULL;
    if (count_out) *count_out = 0;
    mb_dyld_section_t *sec = dyld_lc_find_section_any(&node->lc, "__objc_methname");
    if (!sec || sec->size == 0) return MB_OK;
    void *data = NULL;
    size_t size = 0;
    int rc = dyld_section_runtime(env, node, sec, &data, &size);
    if (rc != MB_OK) return rc;
    if (out) *out = data;
    if (count_out) *count_out = size;
    return MB_OK;
}

static int dyld_objc_sections_common(dyld_env_t *env, mb_dyld_node_t *node,
                                     void **classlist_out,
                                     size_t *classlist_count,
                                     void **selrefs_out,
                                     size_t *selrefs_count,
                                     void **protolist_out,
                                     size_t *protolist_count,
                                     void **cstring_out,
                                     size_t *cstring_count) {
    if (classlist_out) *classlist_out = NULL;
    if (classlist_count) *classlist_count = 0;
    if (selrefs_out) *selrefs_out = NULL;
    if (selrefs_count) *selrefs_count = 0;
    if (protolist_out) *protolist_out = NULL;
    if (protolist_count) *protolist_count = 0;
    if (cstring_out) *cstring_out = NULL;
    if (cstring_count) *cstring_count = 0;
    int rc = dyld_fill_pointer_section(env, node, "__objc_classlist",
                                       classlist_out, classlist_count);
    if (rc != MB_OK) return rc;
    rc = dyld_fill_pointer_section(env, node, "__objc_selrefs",
                                   selrefs_out, selrefs_count);
    if (rc != MB_OK) return rc;
    rc = dyld_fill_pointer_section(env, node, "__objc_protolist",
                                   protolist_out, protolist_count);
    if (rc != MB_OK) return rc;
    return dyld_fill_cstring_section(env, node, cstring_out, cstring_count);
}

static int dyld_objc_refs_common(dyld_env_t *env, mb_dyld_node_t *node,
                                   void **classrefs_out,
                                   size_t *classrefs_count,
                                   void **superrefs_out,
                                   size_t *superrefs_count) {
    if (classrefs_out) *classrefs_out = NULL;
    if (classrefs_count) *classrefs_count = 0;
    if (superrefs_out) *superrefs_out = NULL;
    if (superrefs_count) *superrefs_count = 0;
    int rc = dyld_fill_pointer_section(env, node, "__objc_classrefs",
                                         classrefs_out, classrefs_count);
    if (rc != MB_OK) return rc;
    return dyld_fill_pointer_section(env, node, "__objc_superrefs",
                                       superrefs_out, superrefs_count);
}

/* clang 15+ emits 16-byte __objc_stubs entries that load the class pointer
 * and tail-call objc_msgSend (DB3.4 A). The section is exposed as-is; the
 * C runtime resolves the stub targets. Missing is not an error. */
static int dyld_objc_stubs_common(dyld_env_t *env, mb_dyld_node_t *node,
                                    void **data_out, size_t *size_out,
                                    uint32_t *stub_size_out) {
    if (data_out) *data_out = NULL;
    if (size_out) *size_out = 0;
    if (stub_size_out) *stub_size_out = 0;
    mb_dyld_section_t *sec = dyld_lc_find_section_any(&node->lc,
                                                      "__objc_stubs");
    if (!sec || sec->size == 0) return MB_OK;
    int rc = dyld_section_runtime(env, node, sec, data_out, size_out);
    if (rc != MB_OK) return rc;
    if (stub_size_out) *stub_size_out = sec->reserved2 ? sec->reserved2 : 16;
    return MB_OK;
}

#endif /* MB_DYLD_OBJC_SECTIONS_C */
