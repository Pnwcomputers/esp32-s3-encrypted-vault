package com.pnwcomputers.vault;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.security.GeneralSecurityException;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.HexFormat;

/**
 * Host check for the Android app's PqUnlock against the firmware C code.
 * ML-KEM encapsulation goes through the firmware's own test binary (this JDK
 * need not have ML-KEM); everything else is the app's Java code.
 *
 *   java PqUnlockCheck TEST_PQ EK_HEX MODE PIN   prints the sealed request
 *   java PqUnlockCheck TEST_PQ selftest          parsing and HKDF checks
 */
public final class PqUnlockCheck {
    private static final HexFormat HEX = HexFormat.of();

    public static void main(String[] args) throws Exception {
        String testPq = args[0];
        PqUnlock.Kem kem = ek -> {
            try {
                Process p = new ProcessBuilder(testPq, "encaps", HEX.formatHex(ek)).start();
                String line = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.US_ASCII)).readLine();
                if (p.waitFor() != 0 || line == null) throw new GeneralSecurityException("encaps failed");
                String[] parts = line.trim().split(" ");
                return new byte[][] {HEX.parseHex(parts[0]), HEX.parseHex(parts[1])};
            } catch (java.io.IOException | InterruptedException e) {
                throw new GeneralSecurityException(e);
            }
        };
        if (args.length == 2 && args[1].equals("selftest")) {
            selftest();
            return;
        }
        byte[] ek = HEX.parseHex(args[1]);
        byte[] pin = args[3].getBytes(StandardCharsets.UTF_8);
        // Round-trip the key through the fragment reader exactly as the app reads it.
        PqUnlock.OfferReader reader = new PqUnlock.OfferReader();
        for (byte[] read : offerReads(ek)) check(reader.accept(read) == PqUnlock.STATE_READY, "ready");
        check(reader.complete(), "complete");
        byte[] request = PqUnlock.seal(reader.encapsulationKey(), args[2].equals("1"), pin, kem);
        // Reassemble from the write fragments the app would send.
        byte[] joined = new byte[PqUnlock.REQUEST_SIZE];
        for (int i = 0; i < PqUnlock.requestFragments(); i++) {
            byte[] f = PqUnlock.requestFragment(request, i);
            check(f[0] == PqUnlock.OP_REQUEST && f[1] == i && f.length <= 2 + PqUnlock.FRAGMENT, "fragment");
            check(f.length + 3 <= PqUnlock.MIN_MTU, "fits MTU");
            System.arraycopy(f, 2, joined, i * PqUnlock.FRAGMENT, f.length - 2);
        }
        check(Arrays.equals(joined, request), "reassembly");
        System.out.println(HEX.formatHex(request));
    }

    /** The reads the firmware would answer for this key (vault_ble.c pq_read). */
    static byte[][] offerReads(byte[] ek) throws Exception {
        byte[] id = Arrays.copyOf(MessageDigest.getInstance("SHA-256").digest(ek), 8);
        int count = (ek.length + PqUnlock.FRAGMENT - 1) / PqUnlock.FRAGMENT;
        byte[][] reads = new byte[count][];
        for (int i = 0; i < count; i++) {
            int n = Math.min(PqUnlock.FRAGMENT, ek.length - i * PqUnlock.FRAGMENT);
            byte[] r = new byte[PqUnlock.READ_HEADER + n];
            r[0] = PqUnlock.STATE_READY;
            r[1] = (byte) count;
            System.arraycopy(id, 0, r, 2, 8);
            r[10] = (byte) i;
            r[11] = (byte) n;
            System.arraycopy(ek, i * PqUnlock.FRAGMENT, r, PqUnlock.READ_HEADER, n);
            check(r.length < PqUnlock.MIN_MTU - 1, "read fits one PDU");
            reads[i] = r;
        }
        return reads;
    }

    static void selftest() throws Exception {
        // RFC 5869 test case 1.
        byte[] okm = PqUnlock.hkdfSha256(HEX.parseHex("000102030405060708090a0b0c"),
                HEX.parseHex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b"),
                HEX.parseHex("f0f1f2f3f4f5f6f7f8f9"), 42);
        check(HEX.formatHex(okm).equals("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865"), "HKDF");
        byte[] ek = new byte[PqUnlock.EK_SIZE];
        for (int i = 0; i < ek.length; i++) ek[i] = (byte) (i * 7);
        byte[][] reads = offerReads(ek);
        // A generating vault, then the fragments in order.
        PqUnlock.OfferReader r = new PqUnlock.OfferReader();
        check(r.accept(new byte[PqUnlock.READ_HEADER]) == PqUnlock.STATE_NONE, "none");
        byte[] gen = new byte[PqUnlock.READ_HEADER];
        gen[0] = PqUnlock.STATE_GENERATING;
        check(r.accept(gen) == PqUnlock.STATE_GENERATING, "generating");
        for (byte[] read : reads) r.accept(read);
        check(r.complete() && Arrays.equals(r.encapsulationKey(), ek), "offer");
        // Skipped fragment, repeated fragment, switched key pair, wrong key ID.
        expectFailure(() -> new PqUnlock.OfferReader().accept(reads[1]));
        expectFailure(() -> { PqUnlock.OfferReader x = new PqUnlock.OfferReader(); x.accept(reads[0]); x.accept(reads[0]); });
        expectFailure(() -> {
            PqUnlock.OfferReader x = new PqUnlock.OfferReader();
            x.accept(reads[0]);
            byte[] other = reads[1].clone();
            other[2] ^= 1;
            x.accept(other);
        });
        expectFailure(() -> {
            PqUnlock.OfferReader x = new PqUnlock.OfferReader();
            for (byte[] read : reads) x.accept(read);
            byte[] last = reads[reads.length - 1];
            x.accept(last); // past the end
        });
        expectFailure(() -> {
            byte[][] bad = offerReads(ek);
            bad[3][PqUnlock.READ_HEADER] ^= 1; // key no longer matches its ID
            PqUnlock.OfferReader x = new PqUnlock.OfferReader();
            for (byte[] read : bad) x.accept(read);
            x.encapsulationKey();
        });
        System.out.println("Android PqUnlock checks passed (RFC 5869 HKDF, offer fragments, key ID)");
    }

    interface Failing { void run() throws Exception; }

    static void expectFailure(Failing f) throws Exception {
        try {
            f.run();
        } catch (GeneralSecurityException expected) {
            return;
        }
        throw new AssertionError("expected a GeneralSecurityException");
    }

    static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }
}
