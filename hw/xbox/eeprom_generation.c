diff --git a/hw/xbox/eeprom_generation.c b/hw/xbox/eeprom_generation.c
index f51df73..4e13baa 100644
--- a/hw/xbox/eeprom_generation.c
+++ b/hw/xbox/eeprom_generation.c
@@ -104,17 +104,86 @@ bool xbox_eeprom_generate(const char *file, XboxEEPROMVersion ver) {
     qcrypto_random_bytes(e.online_key, sizeof(e.online_key), &error_fatal);
     memcpy(e.mac, "\x00\x50\xF2", 3);
     qcrypto_random_bytes(e.mac + 3, sizeof(e.mac) - 3, &error_fatal);
-    qcrypto_random_bytes(e.serial, sizeof(e.serial), &error_fatal);
-    for (int i = 0; i < sizeof(e.serial); i++) {
-        e.serial[i] = '0' + (e.serial[i] % 10);
+
+    // Generate a realistic North American Xbox serial: LNNNNNNYWWFF (12 digits)
+    // L = line, N = unit, Y = year, W = week, F = factory
+    {
+        // Weeks counted linearly. y is the year since 2000 (the Y digit).
+        #define XBOX_WEEK(y, w) ((y) * 52 + (w) - 1)
+
+        // Approximate windows for 110V/NTSC production, split by the hardware
+        // revision that matches each EEPROM version.
+        static const struct {
+            XboxEEPROMVersion ver;
+            const char *code;
+            int first, last, lines;
+        } factories[] = {
+            // 1.0: Mexico until just before its switch to 1.1, and Hungary
+            { XBOX_EEPROM_VERSION_R1, "02", XBOX_WEEK(1, 40), XBOX_WEEK(2, 39), 6 },
+            { XBOX_EEPROM_VERSION_R1, "03", XBOX_WEEK(1, 40), XBOX_WEEK(1, 52), 4 },
+            // 1.1 - 1.4: late Mexico and China
+            { XBOX_EEPROM_VERSION_R2, "02", XBOX_WEEK(2, 45), XBOX_WEEK(2, 52), 6 },
+            { XBOX_EEPROM_VERSION_R2, "05", XBOX_WEEK(2, 45), XBOX_WEEK(4, 13), 6 },
+            // 1.6: China
+            { XBOX_EEPROM_VERSION_R3, "05", XBOX_WEEK(4, 14), XBOX_WEEK(5, 52), 6 },
+        };
+        G_STATIC_ASSERT(sizeof(e.serial) == 12);
+
+        // Debug kits have no retail serial scheme, so borrow the 1.0 one
+        XboxEEPROMVersion hw =
+            ver == XBOX_EEPROM_VERSION_D ? XBOX_EEPROM_VERSION_R1 : ver;
+
+        // Weight factories by window length
+        int total = 0;
+        for (int i = 0; i < G_N_ELEMENTS(factories); i++) {
+            if (factories[i].ver == hw) {
+                total += factories[i].last - factories[i].first + 1;
+            }
+        }
+        g_assert(total > 0);
+
+        int f;
+        int pick = g_random_int_range(0, total);      // end is exclusive
+        for (f = 0; f < G_N_ELEMENTS(factories); f++) {
+            if (factories[f].ver != hw) {
+                continue;
+            }
+            int weeks = factories[f].last - factories[f].first + 1;
+            if (pick < weeks) {
+                break;
+            }
+            pick -= weeks;
+        }
+
+        int when = factories[f].first + pick;
+        int year = when / 52;
+        int week = when % 52 + 1;
+        int line = g_random_int_range(1, factories[f].lines + 1);
+        int unit = g_random_int_range(1, 200001);     // per factory, per week
+
+        char buf[13];                                 // 12 digits + NUL
+        snprintf(buf, sizeof(buf), "%1d%06d%1d%02d%s",
+                 line, unit, year, week, factories[f].code);
+        memcpy(e.serial, buf, sizeof(e.serial));      // field has no NUL
+
+        #undef XBOX_WEEK
     }
-    
-    // FIXME: temporarily set default London (GMT+0) time zone and English language
-    memcpy(e.user_section, "\x00\x00\x00\x00\x47\x4D\x54\x00\x42\x53\x54\x00" \
-    "\x00\x00\x00\x00\x00\x00\x00\x00\x0A\x05\x00\x02\x03\x05\x00\x01\x00\x00" \
+
+    // FIXME: temporarily set default US Eastern time zone and English language
+    // Bias is +300 minutes (UTC-5), names are EST/EDT. DST runs from the
+    // second Sunday of March to the first Sunday of November, at 2am.
+    memcpy(e.user_section, "\x2C\x01\x00\x00\x45\x53\x54\x00\x45\x44\x54\x00" \
+    "\x00\x00\x00\x00\x00\x00\x00\x00\x0B\x01\x00\x02\x03\x02\x00\x02\x00\x00" \
     "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\xC4\xFF\xFF\xFF", 44);
     *(uint32_t*)(e.user_section + 0x2C) = cpu_to_le32(1);
 
+    // Video flags (EEPROM offset 0x94): widescreen + 480p + 720p enabled.
+    // Add 0x00040000 for 1080i if wanted.
+    *(uint32_t*)(e.user_section + 0x30) =
+        cpu_to_le32(0x00010000 |   // widescreen (16:9)
+                    0x00080000 |   // 480p
+                    0x00020000);   // 720p
+
     // update checksums
     e.checksum = cpu_to_le32(xbox_eeprom_crc(e.serial, 0x2C));
     e.user_checksum = cpu_to_le32(xbox_eeprom_crc(e.user_section, 0x5C));
