package com.obsidiancore.studio;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Base64;
import java.util.List;
import org.json.JSONObject;
import org.junit.Test;

import static org.junit.Assert.*;

public class ImageGenTest {

    @Test
    public void clampsAndSnapsDimensions() {
        assertEquals(128, ImageGen.clampDimension(10));
        assertEquals(2048, ImageGen.clampDimension(9000));
        assertEquals(1024, ImageGen.clampDimension(1023));
        assertEquals(0, ImageGen.clampDimension(1024) % ImageGen.DIM_STEP);
        assertEquals(0, ImageGen.clampDimension(777) % ImageGen.DIM_STEP);
    }

    @Test
    public void aspectRatiosAreReducedAndProviderFriendly() {
        assertEquals("1:1", ImageGen.aspectRatioFor(1024, 1024));
        assertEquals("16:9", ImageGen.aspectRatioFor(1920, 1080));
        assertEquals("2:3", ImageGen.aspectRatioFor(1024, 1536));

        assertEquals("16:9", ImageGen.nearestAspectRatio(1920, 1080));
        assertEquals("9:16", ImageGen.nearestAspectRatio(720, 1280));
        assertEquals("2:3", ImageGen.nearestAspectRatio(1024, 1536));
        assertEquals("3:2", ImageGen.nearestAspectRatio(1536, 1024));
        assertEquals("4:3", ImageGen.nearestAspectRatio(1024, 768));
        assertEquals("1:1", ImageGen.nearestAspectRatio(0, 0));

        for (int[] preset : ImageGen.PRESETS) {
            String ratio = ImageGen.nearestAspectRatio(preset[0], preset[1]);
            assertTrue("preset " + preset[0] + "x" + preset[1] + " -> " + ratio,
                    java.util.Arrays.asList(ImageGen.RATIOS).contains(ratio));
        }
    }

    @Test
    public void resolutionTiersFollowTheLongEdge() {
        assertEquals("512", ImageGen.resolutionTierFor(512, 512));
        assertEquals("768", ImageGen.resolutionTierFor(768, 512));
        assertEquals("1K", ImageGen.resolutionTierFor(1024, 1024));
        assertEquals("1K", ImageGen.resolutionTierFor(720, 1280));
        assertEquals("1.5K", ImageGen.resolutionTierFor(1536, 1024));
        assertEquals("2K", ImageGen.resolutionTierFor(2048, 2048));
    }

    @Test
    public void parsesCustomSizes() {
        int[] a = ImageGen.parseSize("1024x1536");
        assertNotNull(a);
        assertEquals(1024, a[0]);
        assertEquals(1536, a[1]);

        int[] b = ImageGen.parseSize("1024 - 768".replace("-", "x"));
        assertEquals(1024, b[0]);
        assertEquals(768, b[1]);

        int[] c = ImageGen.parseSize(" 512,512 ");
        assertEquals(512, c[0]);
        assertEquals(512, c[1]);

        int[] clamped = ImageGen.parseSize("5000x100");
        assertEquals(2048, clamped[0]);
        assertEquals(128, clamped[1]);

        assertNull(ImageGen.parseSize("big"));
        assertNull(ImageGen.parseSize("0x100"));
        assertNull(ImageGen.parseSize(""));
    }

    @Test
    public void localSizesFollowThe64PixelGrid() {
        assertEquals(256, ImageGen.clampLocalDimension(10));
        assertEquals(1024, ImageGen.clampLocalDimension(4000));
        assertEquals(512, ImageGen.clampLocalDimension(500));
        assertEquals(0, ImageGen.clampLocalDimension(777) % ImageGen.LOCAL_DIM_STEP);

        assertTrue(ImageGen.isLocalSizeValid(512, 512));
        assertTrue(ImageGen.isLocalSizeValid(768, 512));
        assertFalse(ImageGen.isLocalSizeValid(500, 512));
        assertFalse(ImageGen.isLocalSizeValid(128, 128));
        assertFalse(ImageGen.isLocalSizeValid(2048, 2048));
        assertTrue(ImageGen.isLocalSizeValid(
                ImageGen.clampLocalDimension(1000), ImageGen.clampLocalDimension(700)));
    }

    @Test
    public void pollinationsUrlCarriesPromptModelAndSize() {
        String url = ImageGen.pollinationsUrl("a red panda", "sana", 768, 512, 42);
        assertTrue(url.startsWith("https://image.pollinations.ai/prompt/"));
        assertTrue(url.contains("a%20red%20panda"));
        assertFalse("spaces must not become '+' inside the path", url.contains("+"));
        assertTrue(url.contains("width=768"));
        assertTrue(url.contains("height=512"));
        assertTrue(url.contains("model=sana"));
        assertTrue(url.contains("seed=42"));
    }

    @Test
    public void parsesPollinationsModelLists() {
        List<ImageGen.ModelOption> plain = ImageGen.parsePollinationsModels("[\"sana\"]");
        assertEquals(1, plain.size());
        assertEquals("sana", plain.get(0).id);

        List<ImageGen.ModelOption> objects = ImageGen.parsePollinationsModels("[{\"name\":\"flux\"}]");
        assertEquals("flux", objects.get(0).id);

        assertTrue(ImageGen.parsePollinationsModels("not json").isEmpty());
        assertFalse(ImageGen.fallbackPollinationsModels().isEmpty());
    }

    @Test
    public void parsesOnlyImageModelsFromOpenRouter() {
        String json = "{\"data\":["
            + "{\"id\":\"bytedance-seed/seedream-4.5\",\"name\":\"Seedream 4.5\","
            + "\"architecture\":{\"output_modalities\":[\"image\"]}},"
            + "{\"id\":\"google/gemini-2.5-flash\",\"name\":\"Gemini\","
            + "\"architecture\":{\"output_modalities\":[\"text\"]}},"
            + "{\"id\":\"acme/pic:free\",\"name\":\"Pic\","
            + "\"architecture\":{\"output_modalities\":[\"image\"]}}]}";
        List<ImageGen.ModelOption> models = ImageGen.parseOpenRouterImageModels(json);
        assertEquals(2, models.size());
        assertEquals("bytedance-seed/seedream-4.5", models.get(0).id);
        assertEquals("acme/pic:free", models.get(1).id);
        assertTrue(models.get(1).label().contains("free"));
        assertTrue(ImageGen.parseOpenRouterImageModels("").isEmpty());
    }

    @Test
    public void openRouterBodyUsesExactlyOneSizingStyle() throws Exception {
        JSONObject exact = ImageGen.openRouterImageBody("m", "p", 1024, 1536, true, 7);
        assertEquals("m", exact.getString("model"));
        assertEquals("1024x1536", exact.getString("size"));
        assertFalse(exact.has("aspect_ratio"));
        assertFalse(exact.has("resolution"));
        assertEquals(7, exact.getInt("seed"));

        JSONObject tiered = ImageGen.openRouterImageBody("m", "p", 1024, 1536, false, 0);
        assertEquals("2:3", tiered.getString("aspect_ratio"));
        assertEquals("1.5K", tiered.getString("resolution"));
        assertFalse(tiered.has("size"));
        assertFalse(tiered.has("seed"));
        assertEquals(1, tiered.getInt("n"));
    }

    @Test
    public void readsBase64AndRejectsEmptyResponses() throws Exception {
        String b64 = Base64.getEncoder().encodeToString(new byte[]{1, 2, 3});
        byte[] bytes = ImageGen.imageBytesFromOpenRouterResponse(
            "{\"data\":[{\"b64_json\":\"" + b64 + "\"}]}");
        assertArrayEquals(new byte[]{1, 2, 3}, bytes);

        try {
            ImageGen.imageBytesFromOpenRouterResponse("{\"data\":[]}");
            fail("an empty data array must be an error");
        } catch (IOException expected) {
            assertNotNull(expected.getMessage());
        }
    }

    @Test
    public void modelCacheRoundTrips() {
        List<ImageGen.ModelOption> models = new ArrayList<>();
        models.add(new ImageGen.ModelOption("sana", "free"));
        models.add(new ImageGen.ModelOption("flux", "free"));
        List<ImageGen.ModelOption> back = ImageGen.modelsFromJson(ImageGen.modelsToJson(models));
        assertEquals(2, back.size());
        assertEquals("flux", back.get(1).id);
        assertEquals("free", back.get(1).note);
        assertTrue(ImageGen.modelsFromJson("").isEmpty());
        assertTrue(ImageGen.modelsFromJson("{}").isEmpty());
    }

    @Test
    public void validatesPrompts() {
        assertNotNull(ImageGen.validatePrompt(""));
        assertNotNull(ImageGen.validatePrompt("   "));
        assertNotNull(ImageGen.validatePrompt("ab"));
        assertNull(ImageGen.validatePrompt("a red panda astronaut"));
    }
}
