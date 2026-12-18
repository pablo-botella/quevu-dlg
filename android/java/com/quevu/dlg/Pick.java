package com.quevu.dlg;

import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.webkit.MimeTypeMap;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;

/**
 * The pickers of files of the system. They give no paths: what the user
 * picks has a name of the system, content://..., that only the system
 * opens. The program keeps the leave to open it for as long as the system
 * lets it, from one run to the next.
 */
final class Pick {
    private static final int FILE = 8, SAVE = 9;

    private Pick() {
    }

    /** The kind of file of a pattern like "*.db", or null if nobody knows it. */
    private static String kindOf(String pattern) {
        int dot = pattern.lastIndexOf('.');
        if (dot < 0 || pattern.indexOf('*', dot) >= 0)
            return null;
        return MimeTypeMap.getSingleton().getMimeTypeFromExtension(pattern.substring(dot + 1).toLowerCase());
    }

    /**
     * What to ask the system with: a file that exists, or several, or
     * where to write one. patterns ends each in a zero.
     */
    static Intent ask(int kind, boolean multi, byte[] patterns) {
        ArrayList<String> kinds = new ArrayList<>();
        String first = null; // the first pattern, to name a new file after
        boolean all = false; // some pattern is of no kind the system knows
        for (String p : new String(patterns, StandardCharsets.UTF_8).split("\0")) {
            if (p.isEmpty())
                continue;
            if (first == null)
                first = p;
            String k = kindOf(p);
            if (k == null)
                all = true;
            else if (!kinds.contains(k))
                kinds.add(k);
        }
        int leave = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION;
        if (kind == SAVE) {
            Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).addFlags(leave);
            String k = first == null ? null : kindOf(first);
            i.setType(k != null ? k : "application/octet-stream");
            // With a kind it knows the system adds the extension by itself.
            // Otherwise the name starts with it, for the user to complete.
            int dot = first == null ? -1 : first.lastIndexOf('.');
            if (k == null && dot >= 0 && first.indexOf('*', dot) < 0)
                i.putExtra(Intent.EXTRA_TITLE, first.substring(dot));
            return i;
        }
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).addFlags(leave);
        if (all || kinds.isEmpty())
            i.setType("*/*");
        else if (kinds.size() == 1)
            i.setType(kinds.get(0));
        else
            i.setType("*/*").putExtra(Intent.EXTRA_MIME_TYPES, kinds.toArray(new String[0]));
        if (multi)
            i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        return i;
    }

    /**
     * What the user picked, each name ending in a zero, or nothing. The
     * leave to open them is kept for the next runs, where it can be.
     */
    static byte[] taken(Context app, Intent answer) {
        ArrayList<Uri> uris = new ArrayList<>();
        ClipData many = answer.getClipData();
        if (many != null) {
            for (int i = 0; i < many.getItemCount(); i++)
                if (many.getItemAt(i).getUri() != null)
                    uris.add(many.getItemAt(i).getUri());
        } else if (answer.getData() != null) {
            uris.add(answer.getData());
        }
        int leave = answer.getFlags()
                & (Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
        StringBuilder out = new StringBuilder();
        for (Uri u : uris) {
            try {
                if (leave != 0)
                    app.getContentResolver().takePersistableUriPermission(u, leave);
            } catch (SecurityException e) {
                // Whoever has the file does not let it be kept: it is good
                // for this run, and that is all.
            }
            out.append(u.toString()).append('\0');
        }
        return out.toString().getBytes(StandardCharsets.UTF_8);
    }
}
