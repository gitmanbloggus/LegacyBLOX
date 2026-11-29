/*
    Sound: a thread that streams the engine's mix to an AudioTrack, while the
    game is in front.
*/
package org.legacyblox;

import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;

final class Sound extends Thread {
    private static final int RATE = 22050;      // the engine's mixing rate
    private volatile boolean running = true;

    static native boolean nativeMix(short[] block);

    void finishPlaying() {
        running = false;
        try { join(500); } catch (InterruptedException ignored) { }
    }

    @Override
    public void run() {
        int min = AudioTrack.getMinBufferSize(RATE, AudioFormat.CHANNEL_CONFIGURATION_MONO, AudioFormat.ENCODING_PCM_16BIT);
        if (min <= 0) return;                   // this phone can't: stay silent
        AudioTrack track = new AudioTrack(AudioManager.STREAM_MUSIC, RATE, AudioFormat.CHANNEL_CONFIGURATION_MONO,
                                          AudioFormat.ENCODING_PCM_16BIT, Math.max(min, 8192), AudioTrack.MODE_STREAM);
        if (track.getState() != AudioTrack.STATE_INITIALIZED) return;
        short[] block = new short[1024];
        int idle = 9;       // silent until something plays
        boolean playing = false;
        while (running) {
            // After a moment of silence, pause the track: it saves the battery
            if (nativeMix(block)) idle = 0;
            else if (++idle > 8) {
                if (playing) {
                    track.pause();
                    playing = false;
                }
                try { Thread.sleep(20); } catch (InterruptedException ignored) { }
                continue;
            }
            if (!playing) {
                track.play();
                playing = true;
            }
            track.write(block, 0, block.length);
        }
        track.stop();
        track.release();
    }
}
