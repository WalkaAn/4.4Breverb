Tes DSP multiband di host (butuh g++). Jalankan dari folder ini:

  g++ -O2 -std=c++17 -o test_mb test_mb.cpp && ./test_mb
  g++ -O2 -std=c++17 -o test_chain test_chain.cpp && ./test_chain
  g++ -O2 -std=c++17 -o test_link test_link.cpp && ./test_link
  # cek sintaks audio_engine.cpp tanpa NDK (pakai stub oboe/jni):
  g++ -std=c++17 -fsyntax-only -Istubs -I../../app/src/main/cpp ../../app/src/main/cpp/audio_engine.cpp

Yang dicek: respons rata (crossover), auto level ke target, desis beku saat diam,
efek kontrol sibilance, stabilitas (NaN) dan crossfade antar mode.
  g++ -O2 -std=c++17 -o test_series test_series.cpp \&\& ./test_series   # v4.1: kombinasi Compressor/Multiband
  g++ -O2 -std=c++17 -o test_napas test_napas.cpp && ./test_napas              # v4.4: Reverb Napas (lama ekor, level, ducking halus, stabilitas, CPU)
  g++ -O2 -std=c++17 -o test_napas_chain test_napas_chain.cpp && ./test_napas_chain  # v4.4: dry identik saat OFF, wet terpisah, EQ gema tidak menyentuh dry
