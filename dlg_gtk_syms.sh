#!/bin/sh
# Writes dlg_gtk_syms_linux.h: the list of the functions of GTK and of what
# comes with it that the Linux side calls, one for every G(...) in its
# sources. Run it in this folder after adding a call.
set -e
out=dlg_gtk_syms_linux.h
bs='\'
{
    echo '/* Written by dlg_gtk_syms.sh from every G(...) in the sources. Do not edit. */'
    echo '#ifndef DLG_GTK_SYMS_LINUX_H'
    echo '#define DLG_GTK_SYMS_LINUX_H'
    echo
    echo "#define DLG_GTK_SYMS(X) $bs"
    cat dlg_linux.c pick_linux.c dlg_gtk_linux.h | grep -o 'G([a-z_0-9]*)' | tr -d 'G()' | grep -v '^f$' | LC_ALL=C sort -u |
        while read -r name; do
            echo "    X($name) $bs"
        done
    echo '    /* end */'
    echo
    echo '#endif /* DLG_GTK_SYMS_LINUX_H */'
} >"$out"
