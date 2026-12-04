package com.pnwcomputers.vault;

import java.io.ByteArrayOutputStream;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.util.Arrays;
import javax.crypto.Cipher;
import javax.crypto.Mac;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * Phone side of the VPQ1 post-quantum sealed unlock (docs/POST_QUANTUM.md).
 * Plain Java with no Android dependencies, so the host tests can run it
 * against the firmware's C implementation.
 */
final class PqUnlock {
    /** ML-KEM-768 encapsulation, supplied by the caller (BouncyCastle on Android). */
    interface Kem {
        /** Returns {sharedSecret (32 bytes), ciphertext (1088 bytes)}. */
        byte[][] encapsulate(byte[] encapsulationKey) throws GeneralSecurityException;
    }

    static final int EK_SIZE = 1184;
    static final int CT_SIZE = 1088;
    static final int PIN_MAX = 63;
    static final int PIN_FIELD = 64;
    static final int PLAIN_SIZE = 2 + PIN_FIELD;
    static final int REQUEST_SIZE = CT_SIZE + PLAIN_SIZE + 16;
    static final int KEY_ID_SIZE = 8;
    /** Fragment payload in both directions; fits one ATT PDU at MTU 247. */
    static final int FRAGMENT = 200;
    static final int MIN_MTU = 247;
    static final int READ_HEADER = 2 + KEY_ID_SIZE + 2;
    static final byte OP_OFFER = 0x01;
    static final byte OP_REQUEST = 0x02;
    static final int STATE_NONE = 0, STATE_GENERATING = 1, STATE_READY = 2, STATE_USED = 3, STATE_FAILED = 4;

    private static final byte[] MAGIC = "VPQ1".getBytes(StandardCharsets.US_ASCII);
    private static final byte[] INFO = "esp32-vault ble-pq-unlock v1".getBytes(StandardCharsets.US_ASCII);

    private PqUnlock() {}

    static int requestFragments() {
        return (REQUEST_SIZE + FRAGMENT - 1) / FRAGMENT;
    }

    /** Fragment {@code index} of a sealed request, framed for the PQ characteristic. */
    static byte[] requestFragment(byte[] request, int index) {
        int offset = index * FRAGMENT;
        int length = Math.min(FRAGMENT, request.length - offset);
        byte[] out = new byte[2 + length];
        out[0] = OP_REQUEST;
        out[1] = (byte) index;
        System.arraycopy(request, offset, out, 2, length);
        return out;
    }

    /** Collects the vault's encapsulation key from successive characteristic reads. */
    static final class OfferReader {
        private final ByteArrayOutputStream ek = new ByteArrayOutputStream(EK_SIZE);
        private byte[] keyId;
        private int next;

        /**
         * Feeds one read. Returns the vault state; READY means the fragment was
         * accepted. Throws if the vault switched key pairs or skipped a fragment.
         */
        int accept(byte[] value) throws GeneralSecurityException {
            if (value == null || value.length < READ_HEADER) throw new GeneralSecurityException("short offer read");
            int state = Byte.toUnsignedInt(value[0]);
            if (state != STATE_READY) return state;
            int count = Byte.toUnsignedInt(value[1]);
            byte[] id = Arrays.copyOfRange(value, 2, 2 + KEY_ID_SIZE);
            int index = Byte.toUnsignedInt(value[2 + KEY_ID_SIZE]);
            int length = Byte.toUnsignedInt(value[3 + KEY_ID_SIZE]);
            if (count != (EK_SIZE + FRAGMENT - 1) / FRAGMENT || index != next || length == 0
                    || length > FRAGMENT || value.length != READ_HEADER + length
                    || (keyId != null && !Arrays.equals(keyId, id))
                    || ek.size() + length > EK_SIZE) {
                throw new GeneralSecurityException("offer fragments out of order");
            }
            keyId = id;
            ek.write(value, READ_HEADER, length);
            next++;
            return state;
        }

        boolean complete() {
            return ek.size() == EK_SIZE;
        }

        /** The encapsulation key, checked against the key ID the vault sent. */
        byte[] encapsulationKey() throws GeneralSecurityException {
            byte[] key = ek.toByteArray();
            byte[] hash = MessageDigest.getInstance("SHA-256").digest(key);
            if (key.length != EK_SIZE || !MessageDigest.isEqual(Arrays.copyOf(hash, KEY_ID_SIZE), keyId))
                throw new GeneralSecurityException("encapsulation key does not match its ID");
            return key;
        }
    }

    /**
     * Seals mode + PIN to the vault's single-use key. The PIN bytes are not
     * modified; the caller wipes them.
     */
    static byte[] seal(byte[] ek, boolean readOnly, byte[] pinUtf8, Kem kem) throws GeneralSecurityException {
        if (ek.length != EK_SIZE) throw new GeneralSecurityException("encapsulation key size");
        if (pinUtf8.length < 1 || pinUtf8.length > PIN_MAX) throw new IllegalArgumentException("PIN length");
        for (byte b : pinUtf8) if (b == 0) throw new IllegalArgumentException("PIN contains NUL");

        byte[] plain = new byte[PLAIN_SIZE];
        byte[] okm = null;
        byte[][] encapsulated = null;
        try {
            plain[0] = (byte) (readOnly ? 1 : 0);
            plain[1] = (byte) pinUtf8.length;
            System.arraycopy(pinUtf8, 0, plain, 2, pinUtf8.length);

            encapsulated = kem.encapsulate(ek);
            byte[] shared = encapsulated[0], ct = encapsulated[1];
            if (shared.length != 32 || ct.length != CT_SIZE) throw new GeneralSecurityException("ML-KEM output size");
            byte[] ekHash = MessageDigest.getInstance("SHA-256").digest(ek);
            okm = hkdfSha256(ekHash, shared, INFO, 44);

            byte[] aad = new byte[MAGIC.length + KEY_ID_SIZE];
            System.arraycopy(MAGIC, 0, aad, 0, MAGIC.length);
            System.arraycopy(ekHash, 0, aad, MAGIC.length, KEY_ID_SIZE);
            Cipher gcm = Cipher.getInstance("AES/GCM/NoPadding");
            gcm.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(okm, 0, 32, "AES"),
                    new GCMParameterSpec(128, okm, 32, 12));
            gcm.updateAAD(aad);
            byte[] sealed = gcm.doFinal(plain);

            byte[] request = new byte[REQUEST_SIZE];
            System.arraycopy(ct, 0, request, 0, CT_SIZE);
            System.arraycopy(sealed, 0, request, CT_SIZE, sealed.length);
            return request;
        } finally {
            Arrays.fill(plain, (byte) 0);
            if (okm != null) Arrays.fill(okm, (byte) 0);
            if (encapsulated != null && encapsulated[0] != null) Arrays.fill(encapsulated[0], (byte) 0);
        }
    }

    /** HKDF-SHA256 (RFC 5869). */
    static byte[] hkdfSha256(byte[] salt, byte[] ikm, byte[] info, int length) throws GeneralSecurityException {
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(salt.length == 0 ? new byte[32] : salt, "HmacSHA256"));
        byte[] prk = mac.doFinal(ikm);
        try {
            mac.init(new SecretKeySpec(prk, "HmacSHA256"));
            byte[] out = new byte[length];
            byte[] t = new byte[0];
            for (int done = 0, counter = 1; done < length; counter++) {
                mac.update(t);
                mac.update(info);
                mac.update((byte) counter);
                t = mac.doFinal();
                int n = Math.min(t.length, length - done);
                System.arraycopy(t, 0, out, done, n);
                done += n;
            }
            Arrays.fill(t, (byte) 0);
            return out;
        } finally {
            Arrays.fill(prk, (byte) 0);
        }
    }
}
