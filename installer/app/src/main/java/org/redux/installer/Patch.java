package org.redux.installer;

import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** redux.patch (tools/release/make_patch.py): the new APK as ranges of the original plus the mod's bytes. */
final class Patch {
    interface Progress { void at(long done, long total); }

    private static final long MAX_APK = 1L << 30;

    final String version;
    final long sourceSize, targetSize;
    final String sourceSha, targetSha;
    private final List<long[]> ops = new ArrayList<>();
    private final byte[] data;
    private final int literals;

    Patch(byte[] data) throws IOException {
        this.data = data;
        if (data.length < 12 || !new String(data, 0, 8, StandardCharsets.US_ASCII).equals("REDUXP1\n"))
            throw new IOException("not a patch");
        int size = ByteBuffer.wrap(data, 8, 4).order(ByteOrder.LITTLE_ENDIAN).getInt();
        if (size <= 0 || size > data.length - 12) throw new IOException("bad header");
        String header = new String(data, 12, size, StandardCharsets.UTF_8);
        literals = 12 + size;
        version = find(header, "\"version\":\"([\\w.+-]+)\"").group(1);
        Matcher source = find(header, "\"source\":\\{\"size\":(\\d+),\"sha256\":\"([0-9a-f]{64})\"\\}");
        Matcher target = find(header, "\"target\":\\{\"size\":(\\d+),\"sha256\":\"([0-9a-f]{64})\"\\}");
        sourceSize = Long.parseLong(source.group(1));
        sourceSha = source.group(2);
        targetSize = Long.parseLong(target.group(1));
        targetSha = target.group(2);
        String list = find(header, "\"ops\":\\[([\\[\\]\\d,]*)\\]\\}$").group(1);
        Matcher op = Pattern.compile("\\[(?:0,(\\d+)|1,(\\d+),(\\d+))\\]").matcher(list);
        long total = 0, taken = 0;
        while (op.find()) {
            boolean copy = op.group(1) == null;
            long from = copy ? Long.parseLong(op.group(2)) : taken;
            long n = Long.parseLong(copy ? op.group(3) : op.group(1));
            long limit = copy ? sourceSize : data.length - literals;
            if (n <= 0 || n > limit || from > limit - n) throw new IOException("bad range");
            if (!copy) taken += n;
            total += n;
            ops.add(new long[] {copy ? 1 : 0, from, n});
        }
        if (total != targetSize || targetSize > MAX_APK || sourceSize > MAX_APK) throw new IOException("bad size");
    }

    private static Matcher find(String text, String pattern) throws IOException {
        Matcher m = Pattern.compile(pattern).matcher(text);
        if (!m.find()) throw new IOException("bad header");
        return m;
    }

    boolean isSource(File file) throws IOException {
        return file.length() == sourceSize && sha256(file).equals(sourceSha);
    }

    boolean isTarget(File file) throws IOException {
        return file.length() == targetSize && sha256(file).equals(targetSha);
    }

    /** Writes the new APK; the caller has checked the original. Fails unless the result is exact. */
    void apply(File original, File out, Progress progress) throws IOException {
        MessageDigest hash = digest();
        byte[] buffer = new byte[1 << 16];
        long done = 0;
        try (RandomAccessFile in = new RandomAccessFile(original, "r");
             OutputStream to = new BufferedOutputStream(new FileOutputStream(out), 1 << 18)) {
            for (long[] op : ops) {
                if (op[0] == 1) in.seek(op[1]);
                for (long left = op[2], at = op[1]; left > 0; ) {
                    int n = (int) Math.min(left, buffer.length);
                    if (op[0] == 1) in.readFully(buffer, 0, n);
                    else System.arraycopy(data, literals + (int) at, buffer, 0, n);
                    to.write(buffer, 0, n);
                    hash.update(buffer, 0, n);
                    left -= n;
                    at += n;
                    done += n;
                    progress.at(done, targetSize);
                }
            }
        }
        if (!hex(hash.digest()).equals(targetSha)) throw new IOException("the result does not match");
    }

    static String sha256(File file) throws IOException {
        MessageDigest hash = digest();
        byte[] buffer = new byte[1 << 16];
        try (InputStream in = new FileInputStream(file)) {
            for (int n; (n = in.read(buffer)) > 0; ) hash.update(buffer, 0, n);
        }
        return hex(hash.digest());
    }

    static String hex(byte[] bytes) {
        StringBuilder s = new StringBuilder();
        for (byte b : bytes) s.append(String.format(Locale.ROOT, "%02x", b));
        return s.toString();
    }

    static MessageDigest digest() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException(e);
        }
    }
}
