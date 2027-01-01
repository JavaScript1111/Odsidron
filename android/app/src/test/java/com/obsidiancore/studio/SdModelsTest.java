package com.obsidiancore.studio;

import org.junit.Test;

import static org.junit.Assert.*;

public class SdModelsTest {

    @Test
    public void cataloguePointsAtSingleFileCheckpoints() {
        assertFalse(SdModels.CATALOG.isEmpty());
        for (SdModels.ImageModel model : SdModels.CATALOG) {
            assertTrue(model.url.startsWith("https://huggingface.co/"));
            assertTrue(model.url.contains("/resolve/main/"));
            assertTrue("model file must be loadable on device", SdModels.isModelFile(model.filename));
            assertTrue(model.url.endsWith("/" + model.filename));
            assertTrue(model.bytes > 500L * 1024L * 1024L);
            assertTrue(model.steps > 0);
            assertTrue(model.cfg > 0f);
            assertFalse(model.title.isEmpty());
        }
    }

    @Test
    public void turboIsTheFastOption() {
        int sdSteps = -1;
        int turboSteps = -1;
        for (SdModels.ImageModel model : SdModels.CATALOG) {
            if (model.id.equals("sd15_q4")) sdSteps = model.steps;
            if (model.id.equals("sd_turbo_q8")) turboSteps = model.steps;
        }
        assertTrue(sdSteps > 0);
        assertTrue(turboSteps > 0);
        assertTrue("turbo must need fewer steps than SD 1.5", turboSteps < sdSteps);
    }

    @Test
    public void recognisesModelFilesAndSizes() {
        assertTrue(SdModels.isModelFile("sd.gguf"));
        assertTrue(SdModels.isModelFile("MODEL.SafeTensors"));
        assertTrue(SdModels.isModelFile("old.ckpt"));
        assertFalse(SdModels.isModelFile("notes.txt"));
        assertFalse(SdModels.isModelFile(null));

        assertEquals("?", SdModels.humanSize(0));
        assertTrue(SdModels.humanSize(1_570_000_000L).endsWith("GB"));
        assertTrue(SdModels.humanSize(500L * 1024 * 1024).endsWith("MB"));
    }
}
