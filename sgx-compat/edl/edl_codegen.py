#!/usr/bin/env python3
"""
edl_codegen.py — Minimal EDL parser and code generator for PRISM.

Generates SGX-compatible Enclave_u.h/c (untrusted wrappers) and
Enclave_t.h/c (trusted dispatcher) from an .edl file.

Usage:
    python3 edl_codegen.py Enclave.edl --output-dir Generated/

Features:
  - [in] pointers: copy data IN to enclave-local buffer (TOCTOU protection)
  - [out] pointers: allocate local buffer, copy OUT after function returns
  - [in,out]: copy in before, copy out after
  - [string]: treated as [in] with strlen+1 as count (auto-measured)
  - count=EXPR / size=EXPR: element count / byte size (may reference other params)
  - Scalars: passed directly (no marshalling needed)
  - [user_check] / pointers without a direction: ECALLs pass the host
    capability through unchanged (the enclave dereferences host memory
    directly); OCALLs reject them (a capability cannot cross the OCALL buffer)
  - The trusted dispatcher refuses the argument block, the OCALL buffer and
    every [in]/[out] buffer that lies inside the enclave
    (sgx_is_outside_enclave, as Intel's edger8r does) and returns
    SGX_ERROR_INVALID_PARAMETER / SGX_ERROR_INVALID_FUNCTION
  - OCALLs: enclave-side stubs that marshal into the host-memory ocall_buf
    and exit to the host for dispatch
"""

import re
import sys
import os
import argparse


def parse_edl(edl_path):
    """Parse EDL file, extract trusted and untrusted function declarations."""
    with open(edl_path) as f:
        content = f.read()

    # Remove C-style comments
    content = re.sub(r'/\*.*?\*/', '', content, flags=re.DOTALL)
    content = re.sub(r'//[^\n]*', '', content)

    # Extract enclave name (if any)
    enc_match = re.match(r'\s*enclave\s*{', content)
    if not enc_match:
        raise ValueError("EDL file must start with 'enclave {'")

    # Parse include directives: include "path"
    includes = re.findall(r'include\s+"([^"]+)"', content)

    # Ignore: from "..." import * (SGX EDL imports, not applicable)

    # Find trusted and untrusted blocks
    trusted_funcs = []
    untrusted_funcs = []

    trusted_match = re.search(
        r'trusted\s*{(.*?)}', content, re.DOTALL)
    untrusted_match = re.search(
        r'untrusted\s*{(.*?)}', content, re.DOTALL)

    if trusted_match:
        trusted_funcs = parse_functions(trusted_match.group(1))
    if untrusted_match:
        untrusted_funcs = parse_functions(untrusted_match.group(1))
    
    structs = parse_structs(content)

    return trusted_funcs, untrusted_funcs, includes, structs

def parse_structs(file_content):
    struct_pattern = r'struct\s*(\w+)\s*{(.*?)}'
    field_pattern = r'([a-zA-Z0-9_\s\*]+?)\s+(\w+(?:\[[0-9]*\])?);'
    
    all_structs = []

    for struct_match in re.finditer(struct_pattern, file_content, re.DOTALL):
        struct_name = struct_match.group(1)   # name
        inner_content = struct_match.group(2) # fields
        
        fields_found = re.findall(field_pattern, inner_content)
        cleaned_fields = [[datatype.strip(), name.strip()] for datatype, name in fields_found]
        
        all_structs.append({
            "struct name": struct_name,
            "fields": cleaned_fields
        })
    print('shared structs:')
    for struct in all_structs:
        print(struct)
    # a = input()
    return all_structs


def parse_functions(block):
    """Parse function declarations from a trusted/untrusted block."""
    funcs = []
    # Match: [public] rettype[*] name(params) [propagate_errno] ;
    # rettype can be a pointer type like "char*"
    pattern = re.compile(
        r'(?:public\s+)?([\w]+\s*\*?)\s+(\w+)\s*\(([^)]*)\)\s*(?:propagate_errno\s*)?;',
        re.DOTALL
    )
    for m in pattern.finditer(block):
        ret_type = m.group(1).strip()
        name = m.group(2)
        params_str = m.group(3).strip()
        # Handle "void" parameter — means no params
        if params_str == 'void' or params_str == '':
            params = []
        else:
            params = parse_params(params_str)
        funcs.append({
            'ret_type': ret_type,
            'name': name,
            'params': params,
        })
    return funcs


def parse_params(params_str):
    """Parse parameter list, extracting EDL annotations like [in], [out], [in,out], count=N, size=N."""
    params = []
    # Split on commas that are NOT inside brackets
    parts = split_params(params_str)

    for p in parts:
        p = p.strip()
        if not p or p == 'void':
            continue

        # Extract annotations [in], [out], [in,out], [in, count=N], [string], etc.
        direction = None
        count_expr = None
        size_expr = None
        is_string = False

        annot_match = re.match(r'\[([^\]]*)\]\s*(.*)', p)
        if annot_match:
            annot_str = annot_match.group(1)
            p = annot_match.group(2).strip()

            # Parse direction — use word boundaries to avoid matching
            # "in" inside "count" or "string"
            annot_words = re.split(r'[,\s]+', annot_str)
            has_in = 'in' in annot_words
            has_out = 'out' in annot_words
            if has_in and has_out:
                direction = 'inout'
            elif has_out:
                direction = 'out'
            elif has_in:
                direction = 'in'

            # Parse count=EXPR
            count_match = re.search(r'count\s*=\s*(\w+)', annot_str)
            if count_match:
                count_expr = count_match.group(1)

            # Parse size=EXPR (byte size — used when count is in bytes not elements)
            size_match = re.search(r'size\s*=\s*(\w+)', annot_str)
            if size_match:
                size_expr = size_match.group(1)

            # Parse string
            if 'string' in annot_words:
                is_string = True
                direction = 'in'

        # Now parse "type name" from the remaining string
        # Handle: "struct stat *buf", "float* data", "int *labels", "const char* str", "const void *buf"
        parts2 = p.rsplit(None, 1)
        if len(parts2) == 2:
            ptype = parts2[0]
            pname = parts2[1]
        elif len(parts2) == 1:
            ptype = parts2[0]
            pname = ''
        else:
            continue

        # Normalize pointer: move '*' from name to type
        if pname.startswith('*'):
            ptype += '*'
            pname = pname[1:]

        is_pointer = '*' in ptype

        params.append({
            'type': ptype,
            'name': pname,
            'direction': direction,
            'count': count_expr,
            'size': size_expr,
            'is_string': is_string,
            'is_pointer': is_pointer,
        })

    return params


def split_params(s):
    """Split parameter string on commas, respecting brackets."""
    result = []
    depth = 0
    current = []
    for ch in s:
        if ch == '[':
            depth += 1
        elif ch == ']':
            depth -= 1
        elif ch == ',' and depth == 0:
            result.append(''.join(current))
            current = []
            continue
        current.append(ch)
    if current:
        result.append(''.join(current))
    return result


def base_type(ptype):
    """Get the base type without pointer: 'float*' -> 'float', 'const char*' -> 'char'."""
    t = ptype.replace('*', '').strip()
    t = re.sub(r'\bconst\b', '', t).strip()
    return t


def gen_ecall_id(func, idx):
    return f"ECALL_{func['name'].upper()}"


def gen_ocall_id(func, idx):
    return f"OCALL_{func['name'].upper()}"


def gen_untrusted_header(trusted_funcs, untrusted_funcs, enclave_name, includes=None, structs=[], cxx=False):
    """Generate Enclave_u.h"""
    lines = []
    lines.append(f"/* {enclave_name}_u.h — Generated by PRISM edl_codegen */")
    lines.append(f"#ifndef _{enclave_name.upper()}_U_H_")
    lines.append(f"#define _{enclave_name.upper()}_U_H_\n")
    lines.append("#include <stdint.h>")
    lines.append("#include <stddef.h>")
    lines.append('#include "sgx_error.h"')
    lines.append('#include "sgx_eid.h"')
    if untrusted_funcs:
        lines.append('#include "sgx_ocall.h"')
    if includes:
        lines.append("#define SGX_UNTRUSTED")
        for inc in includes:
            lines.append(f'#include "{inc}"')
    lines.append("")

    # ECALL IDs
    for i, func in enumerate(trusted_funcs):
        lines.append(f"#define {gen_ecall_id(func, i)} {i}")
    lines.append("")

    # OCALL IDs
    for i, func in enumerate(untrusted_funcs):
        lines.append(f"#define {gen_ocall_id(func, i)} {i}")
    if untrusted_funcs:
        lines.append("")

    ### common structs:
    FIELD_TYPE_IDX = 0
    FIELD_NAME_IDX = 1
    for struct in structs:
        lines.append(f"typedef struct {struct['struct name']}{{")
        for field in struct['fields']:
            lines.append(f"    {field[FIELD_TYPE_IDX]} {field[FIELD_NAME_IDX]};")
        lines.append(f"}} {struct['struct name']};\n")

    # Marshalling structs for ECALLs
    for func in trusted_funcs:
        lines.append(f"typedef struct {{")
        lines.append(f"    uint64_t ecall_id;")
        lines.append(f"    uint64_t retval;")
        if untrusted_funcs:
            lines.append(f"    void *ocall_buf;")
        for p in func['params']:
            lines.append(f"    {p['type']} ms_{p['name']};")
        lines.append(f"}} ms_{func['name']}_t;\n")

    # Marshalling structs for OCALLs
    for func in untrusted_funcs:
        lines.append(f"typedef struct {{")
        lines.append(f"    uint64_t ocall_id;")
        lines.append(f"    uint64_t ocall_ret;")
        for p in func['params']:
            lines.append(f"    {p['type']} ms_{p['name']};")
        lines.append(f"}} ms_{func['name']}_t;\n")

    # ECALL wrapper declarations
    for func in trusted_funcs:
        # Intel SGX convention: non-void ECALLs add retval pointer after eid
        params = [f"sgx_enclave_id_t eid"]
        if func['ret_type'] != 'void':
            params.append(f"{func['ret_type']} *retval")
        params.extend([f"{p['type']} {p['name']}" for p in func['params']])
        param_list = ", ".join(params)
        lines.append(f"sgx_status_t {func['name']}({param_list});")

    lines.append("")

    if cxx:
        lines.append("extern \"C\" {\n")

    # OCALL handler declarations (user must implement these)
    for func in untrusted_funcs:
        param_list = ", ".join(
            [f"{p['type']} {p['name']}" for p in func['params']]
        )
        lines.append(f"{func['ret_type']} {func['name']}({param_list});")

    if cxx:
        lines.append("}\n")

    lines.append(f"\n#endif /* _{enclave_name.upper()}_U_H_ */")
    return "\n".join(lines) + "\n"


def gen_untrusted_source(trusted_funcs, untrusted_funcs, enclave_name, cxx=False):
    """Generate Enclave_u.c with ECALL wrappers and OCALL dispatch loop."""
    lines = []
    lines.append(f"/* {enclave_name}_u.c — Generated by PRISM edl_codegen */")
    lines.append(f'#include "{enclave_name}_u.h"')
    lines.append('#include "sgx_urts.h"')
    lines.append('#include "sgx_ocall.h"')
    lines.append('#include <string.h>\n')
    lines.append("extern sgx_status_t sgx_ecall(sgx_enclave_id_t eid, void *args);\n")

    # OCALL dispatch function (host-side)
    if untrusted_funcs:
        lines.append('#include <stdio.h>')
        lines.append('extern "C" void' if cxx else "void")
        lines.append("__ocall_dispatch(ocall_buf_t *buf)")
        lines.append("{")
        #lines.append('    fprintf(stderr, "[DISPATCH] ocall_id=%lu\\n", (unsigned long)buf->ocall_id);')
        lines.append("    switch (buf->ocall_id) {")
        for i, func in enumerate(untrusted_funcs):
            lines.append(f"    case {gen_ocall_id(func, i)}: {{")

            # Build call arguments — must match trusted-side buffer layout
            call_args = []
            offset = 0  # offset within ocall_data
            for p in func['params']:
                if p['is_string']:
                    call_args.append(f"(const char *)(buf->ocall_data + {offset})")
                    offset += 256
                elif p['is_pointer'] and p['direction'] in ('in', 'out', 'inout'):
                    # Data is inline in the buffer — pass pointer to buffer location
                    call_args.append(f"({p['type']})(buf->ocall_data + {offset})")
                    if p.get('size'):
                        offset += 1024
                    else:
                        offset += 256
                else:
                    # scalars only; direction-less pointers are rejected by
                    # the trusted-side generator
                    call_args.append(f"*({p['type']}*)(buf->ocall_data + {offset})")
                    offset += 8

            args_str = ", ".join(call_args)

            if func['ret_type'] == 'void':
                lines.append(f"        {func['name']}({args_str});")
            else:
                lines.append(f"        buf->ocall_ret = (uint64_t){func['name']}({args_str});")
            lines.append(f"        break;")
            lines.append(f"    }}")
        lines.append("    }")
        lines.append("}\n")

    # ECALL wrappers
    for func in trusted_funcs:
        # Intel SGX convention: non-void ECALLs add retval pointer after eid
        params = [f"sgx_enclave_id_t eid"]
        if func['ret_type'] != 'void':
            params.append(f"{func['ret_type']} *retval")
        params.extend([f"{p['type']} {p['name']}" for p in func['params']])
        param_list = ", ".join(params)
        lines.append(f"sgx_status_t")
        lines.append(f"{func['name']}({param_list})")
        lines.append("{")
        if untrusted_funcs:
            lines.append(f"    ocall_buf_t __ocall_buf;")
        lines.append(f"    ms_{func['name']}_t ms;")
        lines.append(f"    ms.ecall_id = {gen_ecall_id(func, 0)};")
        if untrusted_funcs:
            lines.append(f"    ms.ocall_buf = &__ocall_buf;")
        for p in func['params']:
            lines.append(f"    ms.ms_{p['name']} = {p['name']};")
        lines.append(f"    sgx_status_t status = sgx_ecall(eid, &ms);")
        if func['ret_type'] != 'void':
            lines.append(f"    if (retval) *retval = ({func['ret_type']})ms.retval;")
        lines.append(f"    return status;")
        lines.append("}\n")

    return "\n".join(lines) + "\n"


def gen_trusted_header(trusted_funcs, untrusted_funcs, enclave_name, includes=None, structs=[]):
    """Generate Enclave_t.h"""
    lines = []
    lines.append(f"/* {enclave_name}_t.h — Generated by PRISM edl_codegen */")
    lines.append(f"#ifndef _{enclave_name.upper()}_T_H_")
    lines.append(f"#define _{enclave_name.upper()}_T_H_\n")
    lines.append("#include <stdint.h>")
    lines.append("#include <stddef.h>")
    lines.append('#include "sgx_error.h"')
    #lines.append("#define SGX_SUCCESS 0\n")
    #lines.append("typedef uint32_t sgx_status_t;\n")
    if includes:
        for inc in includes:
            lines.append(f'#include "{inc}"')
        lines.append("")

    # ECALL IDs
    for i, func in enumerate(trusted_funcs):
        lines.append(f"#define {gen_ecall_id(func, i)} {i}")
    lines.append("")

    # OCALL IDs
    for i, func in enumerate(untrusted_funcs):
        lines.append(f"#define {gen_ocall_id(func, i)} {i}")
    if untrusted_funcs:
        lines.append("")

    ### common structs:
    FIELD_TYPE_IDX = 0
    FIELD_NAME_IDX = 1
    for struct in structs:
        lines.append(f"typedef struct {struct['struct name']}{{")
        for field in struct['fields']:
            print(f"Adding field = {field}")
            lines.append(f"    {field[FIELD_TYPE_IDX]} {field[FIELD_NAME_IDX]};")
        lines.append(f"}} {struct['struct name']};\n")

    # Marshalling structs for ECALLs
    for func in trusted_funcs:
        lines.append(f"typedef struct {{")
        lines.append(f"    uint64_t ecall_id;")
        lines.append(f"    uint64_t retval;")
        if untrusted_funcs:
            lines.append(f"    void *ocall_buf;")
        for p in func['params']:
            lines.append(f"    {p['type']} ms_{p['name']};")
        lines.append(f"}} ms_{func['name']}_t;\n")

    # Marshalling structs for OCALLs
    for func in untrusted_funcs:
        lines.append(f"typedef struct {{")
        lines.append(f"    uint64_t ocall_id;")
        lines.append(f"    uint64_t ocall_ret;")
        for p in func['params']:
            lines.append(f"    {p['type']} ms_{p['name']};")
        lines.append(f"}} ms_{func['name']}_t;\n")

    # OCALL wrapper declarations (enclave calls these — hidden → PCC-relative)
    if untrusted_funcs:
        lines.append("\n#ifdef __cplusplus")
        lines.append('extern "C" {')
        lines.append("#endif")
    for func in untrusted_funcs:
        # Intel SGX convention: all OCALLs return sgx_status_t
        # Non-void OCALLs add retval pointer as first parameter
        params = []
        if func['ret_type'] != 'void':
            params.append(f"{func['ret_type']} *retval")
        params.extend([f"{p['type']} {p['name']}" for p in func['params']])
        param_list = ", ".join(params)
        lines.append(f"sgx_status_t {func['name']}({param_list});")
    if untrusted_funcs:
        lines.append("#ifdef __cplusplus")
        lines.append("}")
        lines.append("#endif")

    lines.append(f"\n#endif /* _{enclave_name.upper()}_T_H_ */")
    return "\n".join(lines) + "\n"


def gen_copy_size_expr(param, func):
    """Generate the byte-size expression for a copy operation."""
    btype = base_type(param['type'])
    if param['is_string']:
        return f"__ecall_strlen(ms->ms_{param['name']}) + 1"
    elif param.get('size'):
        # size= gives byte count directly (references another param)
        size = param['size']
        if size.isdigit():
            return size
        else:
            return f"ms->ms_{size}"
    elif param['count']:
        count = param['count']
        if count.isdigit():
            return f"({count} * sizeof({btype}))"
        else:
            return f"(ms->ms_{count} * sizeof({btype}))"
    else:
        return f"sizeof({btype})"


def gen_count_expr(param, func):
    """Generate the element count expression (for VLA sizing — in bytes when size= is used)."""
    if param['is_string']:
        return f"(__ecall_strlen(ms->ms_{param['name']}) + 1)"
    elif param.get('size'):
        # size= gives byte count — VLA will be uint8_t array
        size = param['size']
        if size.isdigit():
            return size
        else:
            return f"ms->ms_{size}"
    elif param['count']:
        count = param['count']
        if count.isdigit():
            return count
        else:
            return f"ms->ms_{count}"
    else:
        return "1"


def needs_strlen(trusted_funcs, untrusted_funcs):
    """Check if any ECALL/OCALL parameter uses [string]."""
    for func in trusted_funcs + untrusted_funcs:
        for p in func['params']:
            if p['is_string']:
                return True
    return False


def gen_trusted_source(trusted_funcs, untrusted_funcs, enclave_name, cxx=False, pvt_report=False):
    """Generate Enclave_t.c — ECALL dispatcher with copy-in/copy-out + OCALL stubs.

    pvt_report: measurement mode. The dispatcher prints the trusted runtime's
    one-line `[pvt] REPORT` (temporal allocator counters) after every ECALL
    body, and the runtime's diagnostic sink __pvt_debug is routed through the
    enclave's first string-print OCALL, so application sources need no
    instrumentation at all."""
    lines = []
    lines.append(f"/* {enclave_name}_t.c — Generated by PRISM edl_codegen */")
    lines.append(f'#include "{enclave_name}_t.h"')
    lines.append('#include "sgx_trts.h"')
    lines.append('#include "sgx_ocall.h"')
    lines.append('#include <stdint.h>')
    lines.append('#include <stddef.h>')
    lines.append('#include <stdlib.h>')
    if pvt_report:
        lines.append('#include "enclave_pvt.h"')
    lines.append('')

    # Capability-preserving memcpy for freestanding enclave (no libc)
    lines.append("/* Cap-preserving memcpy — copies in cap-width chunks when both aligned */")
    lines.append("static void *__ecall_memcpy(void *dst, const void *src, size_t n)")
    lines.append("{")
    lines.append("#if __has_feature(capabilities)")
    lines.append("    const size_t CAP_SZ = sizeof(void *);")
    lines.append("    char *d = (char *)dst;")
    lines.append("    const char *s = (const char *)src;")
    lines.append("    if (((uintptr_t)d % CAP_SZ) == 0 && ((uintptr_t)s % CAP_SZ) == 0) {")
    lines.append("        while (n >= CAP_SZ) {")
    lines.append("            *(void **)d = *(void * const *)s;")
    lines.append("            d += CAP_SZ; s += CAP_SZ; n -= CAP_SZ;")
    lines.append("        }")
    lines.append("    }")
    lines.append("    if (((uintptr_t)d % 8) == 0 && ((uintptr_t)s % 8) == 0) {")
    lines.append("        while (n >= 8) {")
    lines.append("            *(uint64_t *)d = *(const uint64_t *)s;")
    lines.append("            d += 8; s += 8; n -= 8;")
    lines.append("        }")
    lines.append("    }")
    lines.append("    if (((uintptr_t)d % 4) == 0 && ((uintptr_t)s % 4) == 0) {")
    lines.append("        while (n >= 4) {")
    lines.append("            *(uint32_t *)d = *(const uint32_t *)s;")
    lines.append("            d += 4; s += 4; n -= 4;")
    lines.append("        }")
    lines.append("    }")
    lines.append("    while (n--) *d++ = *s++;")
    lines.append("#else")
    lines.append("    char *d = (char *)dst;")
    lines.append("    const char *s = (const char *)src;")
    lines.append("    for (size_t i = 0; i < n; i++) d[i] = s[i];")
    lines.append("#endif")
    lines.append("    return dst;")
    lines.append("}\n")

    # Freestanding strlen if needed
    if needs_strlen(trusted_funcs, untrusted_funcs):
        lines.append("/* Freestanding strlen — enclave has no libc */")
        lines.append("static size_t __ecall_strlen(const char *s)")
        lines.append("{")
        lines.append("    size_t n = 0;")
        lines.append("    while (s[n]) n++;")
        lines.append("    return n;")
        lines.append("}\n")

    # Forward declarations of the actual enclave functions (hidden → PCC-relative call)
    for func in trusted_funcs:
        if func['params']:
            param_list = ", ".join(
                [f"{p['type']} {p['name']}" for p in func['params']]
            )
        else:
            param_list = "void"
        lines.append(f"extern {func['ret_type']} {func['name']}({param_list});")
    lines.append("")

    # OCALL stubs — enclave-side wrappers that signal host
    if untrusted_funcs:
        lines.append("/* OCALL: get buffer from trampoline (avoids global/captable) */")
        if cxx:
            lines.append("extern\"C\"{")
        lines.append("__attribute__((visibility(\"hidden\"))) extern void *__tee_get_ocall_buf(void);")
        lines.append("__attribute__((visibility(\"hidden\"))) extern void __tee_ocall_exit(void);\n")
        if cxx:
            lines.append("}\n")
        for i, func in enumerate(untrusted_funcs):
            # Intel SGX convention: all OCALLs return sgx_status_t
            # Non-void OCALLs add retval pointer as first parameter
            params = []
            if func['ret_type'] != 'void':
                params.append(f"{func['ret_type']} *retval")
            params.extend([f"{p['type']} {p['name']}" for p in func['params']])
            param_list = ", ".join(params)
            # Use extern "C" so C callers (ocall_interface.c) can resolve these
            if cxx:
                lines.append(f"extern \"C\" __attribute__((visibility(\"hidden\"))) sgx_status_t {func['name']}({param_list})")
            else:
                lines.append(f"__attribute__((visibility(\"hidden\"))) sgx_status_t {func['name']}({param_list})")
            lines.append("{")
            lines.append(f"    uint8_t *__buf = (uint8_t *)__tee_get_ocall_buf();")
            lines.append(f"    *(uint64_t *)(__buf + 0) = {gen_ocall_id(func, i)};")
            # Pack parameters into the buffer after ocall_id(8) + ocall_ret(8)
            offset = 16
            # Track [out]/[inout] pointer params for post-OCALL copy-back
            out_copies = []
            for p in func['params']:
                if p['is_pointer'] and p['is_string']:
                    # For strings, copy the string content inline
                    lines.append(f"    {{")
                    lines.append(f"        size_t __len = __ecall_strlen({p['name']}) + 1;")
                    lines.append(f"        __ecall_memcpy(__buf + {offset}, {p['name']}, __len);")
                    lines.append(f"    }}")
                    offset += 256  # reserve space for string
                elif p['is_pointer'] and p['direction'] in ('in', 'inout'):
                    # [in] or [inout] pointer: copy data TO the OCALL buffer
                    if p.get('size'):
                        size_param = p['size']
                        lines.append(f"    __ecall_memcpy(__buf + {offset}, {p['name']}, {size_param});")
                    elif p['count']:
                        btype = base_type(p['type'])
                        count = p['count']
                        lines.append(f"    __ecall_memcpy(__buf + {offset}, {p['name']}, {count} * sizeof({btype}));")
                    else:
                        btype = base_type(p['type'])
                        lines.append(f"    __ecall_memcpy(__buf + {offset}, {p['name']}, sizeof({btype}));")
                    if p['direction'] == 'inout':
                        # Need copy-back after OCALL returns
                        if p.get('size'):
                            out_copies.append((p, offset, p['size']))
                        elif p['count']:
                            btype = base_type(p['type'])
                            out_copies.append((p, offset, f"{p['count']} * sizeof({btype})"))
                        else:
                            btype = base_type(p['type'])
                            out_copies.append((p, offset, f"sizeof({btype})"))
                    # Reserve space: use size param if available, else fixed 256 bytes
                    if p.get('size'):
                        offset += 1024  # generous reservation for struct-sized data
                    else:
                        offset += 256
                elif p['is_pointer'] and p['direction'] == 'out':
                    # [out] pointer: reserve space, host fills it, copy back after
                    if p.get('size'):
                        out_copies.append((p, offset, p['size']))
                    elif p['count']:
                        btype = base_type(p['type'])
                        out_copies.append((p, offset, f"{p['count']} * sizeof({btype})"))
                    else:
                        btype = base_type(p['type'])
                        out_copies.append((p, offset, f"sizeof({btype})"))
                    # Store offset info for host to know where to write
                    lines.append(f"    /* [out] {p['name']} at offset {offset} */")
                    if p.get('size'):
                        offset += 1024
                    else:
                        offset += 256
                elif p['is_pointer']:
                    # A raw pointer cannot cross the OCALL buffer: a purecap
                    # pointer is a 16-byte capability (the old code stored it
                    # into an 8-byte slot, misaligned for odd slots) and the
                    # host cannot rebuild a valid capability from an address.
                    raise SystemExit(
                        f"edl_codegen: OCALL {func['name']}: pointer parameter "
                        f"'{p['name']}' needs [in]/[out]/[inout] or [string]; "
                        f"raw/[user_check] pointers cannot cross the OCALL buffer")
                else:
                    lines.append(f"    *(({p['type']}*)(__buf + {offset})) = {p['name']};")
                    offset += 8
            lines.append(f"    __tee_ocall_exit();")
            # Copy-back for [out] and [inout] params
            for p, p_offset, p_size in out_copies:
                lines.append(f"    __ecall_memcpy({p['name']}, __buf + {p_offset}, {p_size});")
            if func['ret_type'] != 'void':
                if '*' in func['ret_type']:
                    # Pointer return: read as uintptr_t (CHERI provenance cannot survive OCALL boundary)
                    lines.append(f"    if (retval) *retval = ({func['ret_type']})(uintptr_t)(*(uint64_t *)(__buf + 8));")
                else:
                    lines.append(f"    if (retval) *retval = ({func['ret_type']})(*(uint64_t *)(__buf + 8));")
            lines.append(f"    return SGX_SUCCESS;")
            lines.append("}\n")

    if pvt_report:
        sink = next((f for f in untrusted_funcs
                     if len(f['params']) == 1 and f['params'][0]['is_string']
                     and f['params'][0]['direction'] == 'in' and f['ret_type'] == 'void'), None)
        if sink is None:
            raise SystemExit("--pvt-report needs an OCALL `void f([in, string] const char *)` to print through")
        lines.append("/* --pvt-report: the runtime's diagnostic/report sink, routed through the")
        lines.append(" * enclave's own string-print OCALL (overrides the runtime's weak no-op). */")
        lines.append(("extern \"C\" " if cxx else "") + f"void __pvt_debug(const char *msg) {{ {sink['name']}(msg); }}\n")

    # Dispatcher function (hidden — called by trampoline via PCC-relative)
    if cxx:
        lines.append("extern \"C\" __attribute__((visibility(\"hidden\"))) uint64_t")
    else:
        lines.append("__attribute__((visibility(\"hidden\"))) uint64_t")

    lines.append("__ecall_dispatch(void *args)")
    lines.append("{")
    lines.append("    /* The marshalling block and the OCALL buffer must live in host memory:")
    lines.append("     * a hostile host may hand us pointers into our own image. Same check")
    lines.append("     * as Intel's edger8r (sgx_is_outside_enclave). Nothing is dereferenced")
    lines.append("     * before these tests pass. The return value is the ECALL status the")
    lines.append("     * trampoline hands back to the host in a0. */")
    lines.append("    if (!sgx_is_outside_enclave(args, 24))")
    lines.append("        return SGX_ERROR_INVALID_PARAMETER;")
    lines.append("    void *__ocall_buf = *(void **)((char *)args + 16);")
    lines.append("    if (__ocall_buf && !sgx_is_outside_enclave(__ocall_buf, sizeof(ocall_buf_t)))")
    lines.append("        return SGX_ERROR_INVALID_PARAMETER;")
    lines.append("    uint64_t ecall_id = *(uint64_t *)args;")
    lines.append("    switch (ecall_id) {")

    for i, func in enumerate(trusted_funcs):
        lines.append(f"    case {gen_ecall_id(func, i)}: {{")
        if func['params'] or func['ret_type'] != 'void':
            lines.append(f"        ms_{func['name']}_t *ms = (ms_{func['name']}_t *)args;")
            lines.append(f"        if (!sgx_is_outside_enclave(ms, sizeof(*ms)))")
            lines.append(f"            return SGX_ERROR_INVALID_PARAMETER;")
        else:
            lines.append(f"        (void)args;")

        # Every [in]/[out]/[inout] host buffer must be outside the enclave.
        for p in func['params']:
            if not p['is_pointer'] or p['direction'] is None:
                continue
            size_expr = gen_copy_size_expr(p, func)
            lines.append(f"        if (ms->ms_{p['name']} && !sgx_is_outside_enclave(ms->ms_{p['name']}, {size_expr}))")
            lines.append(f"            return SGX_ERROR_INVALID_PARAMETER;")

        # Generate local buffers (heap-allocated) and copy-in for [in] and [inout] pointer params
        local_vars = []
        for p in func['params']:
            if not p['is_pointer'] or p['direction'] is None:
                continue

            btype = base_type(p['type'])
            count = gen_count_expr(p, func)
            size_expr = gen_copy_size_expr(p, func)
            local_name = f"__local_{p['name']}"

            if p['is_string']:
                lines.append(f"        char *{local_name} = (char *)malloc({count});")
            elif p.get('size'):
                lines.append(f"        uint8_t *{local_name} = (uint8_t *)malloc({count});")
            else:
                lines.append(f"        {btype} *{local_name} = ({btype} *)malloc({count} * sizeof({btype}));")
            local_vars.append((p, local_name, size_expr))

            # Copy-in for [in] or [inout]
            if p['direction'] in ('in', 'inout'):
                lines.append(f"        __ecall_memcpy({local_name}, ms->ms_{p['name']}, {size_expr});")

        # Build call arguments: local buffers for pointers, ms fields for scalars
        call_args = []
        for p in func['params']:
            if p['is_pointer'] and p['direction'] is not None:
                if p.get('size'):
                    # Cast uint8_t buffer back to original pointer type
                    call_args.append(f"({p['type']})__local_{p['name']}")
                else:
                    call_args.append(f"__local_{p['name']}")
            else:
                call_args.append(f"ms->ms_{p['name']}")

        args_str = ", ".join(call_args)
        if func['ret_type'] == 'void':
            lines.append(f"        {func['name']}({args_str});")
        else:
            lines.append(f"        ms->retval = (uint64_t){func['name']}({args_str});")
        if pvt_report:
            lines.append(f"        tee_pvt_report();   /* --pvt-report: allocator counters at the end of the ECALL body */")

        # Copy-out for [out] or [inout]
        for p, local_name, size_expr in local_vars:
            if p['direction'] in ('out', 'inout'):
                lines.append(f"        __ecall_memcpy(ms->ms_{p['name']}, {local_name}, {size_expr});")

        # Free heap-allocated local buffers
        for p, local_name, size_expr in local_vars:
            lines.append(f"        free({local_name});")

        lines.append(f"        break;")
        lines.append(f"    }}")

    lines.append("    default:")
    lines.append("        return SGX_ERROR_INVALID_FUNCTION;")
    lines.append("    }")
    lines.append("    return SGX_SUCCESS;")
    lines.append("}\n")

    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description="PRISM EDL code generator")
    parser.add_argument("edl_file", help="Path to .edl file")
    parser.add_argument("--output-dir", default="Generated",
                        help="Output directory for generated files")
    parser.add_argument("--enclave_c_or_cxx", help="Enclave_t and Enclave_u as C or CXX files ('c' or 'cxx')", default="c")
    parser.add_argument("--pvt-report", action="store_true",
                        help="measurement mode: print the runtime's [pvt] REPORT after every ECALL and route "
                             "__pvt_debug through the enclave's first string-print OCALL (no app instrumentation)")
    args = parser.parse_args()

    edl_path = args.edl_file
    out_dir = args.output_dir

    if args.enclave_c_or_cxx == 'cxx':
        suffix = 'cpp'
    else:
        suffix = 'c'

    os.makedirs(out_dir, exist_ok=True)

    enclave_name = os.path.splitext(os.path.basename(edl_path))[0]
    trusted_funcs, untrusted_funcs, includes, structs = parse_edl(edl_path)

    print(f"Parsed {edl_path}: {len(trusted_funcs)} ECALLs, "
          f"{len(untrusted_funcs)} OCALLs, "
          f"{len(structs)} STRUCTS")
    if includes:
        print(f"  Includes: {includes}")


    # Generate files
    with open(os.path.join(out_dir, f"{enclave_name}_u.h"), 'w') as f:
        f.write(gen_untrusted_header(trusted_funcs, untrusted_funcs, enclave_name, includes, structs, suffix=='cpp'))
    with open(os.path.join(out_dir, f"{enclave_name}_u.{suffix}"), 'w') as f:
        f.write(gen_untrusted_source(trusted_funcs, untrusted_funcs, enclave_name, suffix=='cpp'))
    with open(os.path.join(out_dir, f"{enclave_name}_t.h"), 'w') as f:
        f.write(gen_trusted_header(trusted_funcs, untrusted_funcs, enclave_name, includes, structs))
    with open(os.path.join(out_dir, f"{enclave_name}_t.{suffix}"), 'w') as f:
        f.write(gen_trusted_source(trusted_funcs, untrusted_funcs, enclave_name, suffix=='cpp', pvt_report=args.pvt_report))

    print(f"Generated: {enclave_name}_u.h, {enclave_name}_u.{suffix}, "
          f"{enclave_name}_t.h, {enclave_name}_t.{suffix} in {out_dir}/")


if __name__ == "__main__":
    main()
