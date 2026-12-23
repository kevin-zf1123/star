package org.star.animation;

import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.FileObserver;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.util.AtomicFile;
import android.util.Log;
import android.widget.Toast;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowManager;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.Charset;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;
import org.libsdl.app.SDLActivity;

public final class StarActivity extends SDLActivity {
    public long pictureClipboardVersion() {
        android.content.ClipboardManager manager = getSystemService(android.content.ClipboardManager.class);
        android.content.ClipDescription desc = manager != null ? manager.getPrimaryClipDescription() : null;
        return desc == null ? 0 : desc.getTimestamp();
    }
    public byte[] pictureClipboardUri() {
        android.content.ClipboardManager manager = getSystemService(android.content.ClipboardManager.class);
        android.content.ClipData clip = manager != null ? manager.getPrimaryClip() : null;
        if (clip == null) return null;
        for (int i = 0; i < clip.getItemCount(); ++i) {
            Uri uri = clip.getItemAt(i).getUri();
            if (uri != null && "content".equals(uri.getScheme()))
                return uri.toString().getBytes(StandardCharsets.UTF_8);
        }
        return null;
    }
    // The decoder runs on the import worker and reads only the URI from
    // the explicit clipboard request. Do not enumerate the media library.
    public int[] readClipboardPicture(byte[] address) throws IOException {
        Uri uri = Uri.parse(new String(address, StandardCharsets.UTF_8));
        android.graphics.BitmapFactory.Options options = new android.graphics.BitmapFactory.Options();
        options.inJustDecodeBounds = true;
        try (InputStream data = getContentResolver().openInputStream(uri)) {
            android.graphics.BitmapFactory.decodeStream(data, null, options);
        }
        if (options.outWidth <= 0 || options.outHeight <= 0 ||
                (long)options.outWidth * options.outHeight > 67108864L) return null;
        options.inJustDecodeBounds = false;
        options.inPreferredConfig = android.graphics.Bitmap.Config.ARGB_8888;
        try (InputStream data = getContentResolver().openInputStream(uri)) {
            android.graphics.Bitmap image = android.graphics.BitmapFactory.decodeStream(data, null, options);
            if (image == null) return null;
            try {
                int w = image.getWidth(), h = image.getHeight();
                int[] result = new int[Math.addExact(Math.multiplyExact(w,h),2)];
                result[0] = w;
                result[1] = h;
                image.getPixels(result,2,w,0,0,w,h);
                return result;
            } finally { image.recycle(); }
        }
    }

    private static final int EXPORT_PROJECT = 0x5354;
    private static final int CSP_DIRECTORY = 0x5355;
    private volatile byte[] cspSelection;
    private boolean pickingMaterials;
    private String cspLocale;
    private File selectedProject;
    private String copiedMessage;
    private String failedMessage;
    private final Map<Integer, Boolean> pending = new HashMap<>();
    private final Map<String, FileObserver> exports = new HashMap<>();

    // SurfaceView can otherwise stretch the previous buffer while Vulkan
    // recreates the swapchain. Finish the system redraw from the first
    // correctly sized frame, without blocking the main looper on SDL.
    private final class Redraw implements SurfaceHolder.Callback2 {
        private volatile Runnable pending;
        private int width, height;
        @Override public void surfaceCreated(SurfaceHolder holder) {}
        @Override public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
            width = w;
            height = h;
        }
        @Override public void surfaceDestroyed(SurfaceHolder holder) { finish(pending); }
        @Override public void surfaceRedrawNeeded(SurfaceHolder holder) {}
        @Override public void surfaceRedrawNeededAsync(SurfaceHolder holder, Runnable done) {
            finish(pending);
            pending = done;
            // Cover cold startup, a hidden Activity and a lost graphics device.
            getWindow().getDecorView().postDelayed(() -> finish(done), 1000);
        }
        private void finish(Runnable done) {
            if (done == null || done != pending) return;
            pending = null;
            done.run();
        }
        void submitted(int w, int h) {
            Runnable done = pending;
            if (done == null) return;
            runOnUiThread(() -> {
                if (width == w && height == h) finish(done);
            });
        }
    }
    // Retain a single, unscaled view of the previous surface during a
    // quarter turn. SurfaceView itself can stretch its last buffer before
    // the Vulkan swapchain receives the new extent.
    private final class RotationCover extends android.view.View {
        final android.graphics.Bitmap pixels;
        final int angle;
        boolean copied;
        RotationCover(int width, int height, int angle) {
            super(StarActivity.this);
            this.angle = angle;
            pixels = android.graphics.Bitmap.createBitmap(width, height, android.graphics.Bitmap.Config.ARGB_8888);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        }
        @Override protected void onDraw(android.graphics.Canvas canvas) {
            if (!copied) return;
            canvas.drawColor(0xff1a1b20);
            canvas.translate(getWidth() * .5f, getHeight() * .5f);
            canvas.rotate(angle);
            canvas.drawBitmap(pixels, -pixels.getWidth() * .5f, -pixels.getHeight() * .5f, null);
        }
        void release() {
            if (rotationCover == this) rotationCover = null;
            if (mLayout != null && getParent() == mLayout) mLayout.removeView(this);
        }
    }
    private volatile RotationCover rotationCover;
    private int surfaceRotation;
    @Override public void onConfigurationChanged(android.content.res.Configuration config) {
        int rotation = SDLActivity.getCurrentRotation();
        int delta = surfaceRotation - rotation;
        surfaceRotation = rotation;
        if (orientationLocked && mSurface instanceof SurfaceView && delta % 180 != 0 && mLayout != null) {
            SurfaceView surface = (SurfaceView)mSurface;
            int width = surface.getWidth(), height = surface.getHeight();
            if (width > 0 && height > 0 && surface.getHolder().getSurface().isValid()) {
                if (rotationCover != null) rotationCover.release();
                try {
                    RotationCover cover = new RotationCover(width, height, delta);
                    rotationCover = cover;
                    mLayout.addView(cover, -1, -1);
                    mLayout.getViewTreeObserver().addOnPreDrawListener(
                        new android.view.ViewTreeObserver.OnPreDrawListener() {
                            @Override public boolean onPreDraw() {
                                if (rotationCover == cover && !cover.copied) return false;
                                mLayout.getViewTreeObserver().removeOnPreDrawListener(this);
                                return true;
                            }
                        });
                    android.view.PixelCopy.request(surface, cover.pixels, result -> {
                        if (rotationCover != cover) return;
                        if (result == android.view.PixelCopy.SUCCESS) {
                            cover.copied = true;
                            cover.invalidate();
                        } else cover.release();
                    }, new android.os.Handler(getMainLooper()));
                    cover.postDelayed(cover::release, 1500);
                } catch (RuntimeException | OutOfMemoryError failure) {
                    if (rotationCover != null) rotationCover.release();
                }
            }
        }
        super.onConfigurationChanged(config);
        // A display rotation is also possible without an accelerometer.
        if (mSurface != null && mCurrentRotation != rotation) {
            mCurrentRotation = rotation;
            SDLActivity.onNativeRotationChanged(rotation);
        }
    }
    private final Redraw redraw = new Redraw();
    private volatile boolean orientationLocked;
    public void windowPresented(int width, int height, boolean locked) {
        redraw.submitted(width, height);
        RotationCover cover = rotationCover;
        if (cover != null && (width != cover.pixels.getWidth() || height != cover.pixels.getHeight())) {
            runOnUiThread(() -> {
                if (cover == rotationCover && width == redraw.width && height == redraw.height)
                    cover.postOnAnimation(() -> cover.postOnAnimation(cover::release));
            });
        }
        if (orientationLocked == locked) return;
        orientationLocked = locked;
        runOnUiThread(() -> {
            WindowManager.LayoutParams layout = getWindow().getAttributes();
            layout.rotationAnimation = orientationLocked ? WindowManager.LayoutParams.ROTATION_ANIMATION_JUMPCUT
                                                          : WindowManager.LayoutParams.ROTATION_ANIMATION_SEAMLESS;
            getWindow().setAttributes(layout);
        });
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        surfaceRotation = SDLActivity.getCurrentRotation();
        if (mSurface != null) {
            ((SurfaceView)mSurface).getHolder().addCallback(redraw);
            mSurface.setOnDragListener((view, event) -> {
                ImageTarget target = imageTarget;
                return target != null && target.drag(view, event);
            });
        }
        WindowManager.LayoutParams layout = getWindow().getAttributes();
        layout.rotationAnimation = WindowManager.LayoutParams.ROTATION_ANIMATION_SEAMLESS;
        getWindow().setAttributes(layout);
        // STAR's async catalog loader expects ordinary files in a stable directory.
        for (String locale : new String[]{"zh-Hans", "ja", "en"}) {
            String resource = "locales/" + locale + ".msgpack";
            AtomicFile file = new AtomicFile(new File(getFilesDir(), resource));
            FileOutputStream out = null;
            try (InputStream in = getAssets().open(resource)) {
                out = file.startWrite();
                copy(in, out);
                file.finishWrite(out);
            } catch (IOException failure) {
                if (out != null) file.failWrite(out);
                Log.e("STAR", "Unable to install catalog " + locale, failure);
                finish();
                return;
            }
        }
    }

    // Bionic iconv supports Unicode and ASCII. Use the platform's legacy
    // charsets, rejecting both malformed input and unrepresentable output.
    private static Charset charset(String name) {
        switch (name) {
            case "CP936": return Charset.forName("GBK");
            case "CP932": return Charset.forName("windows-31j");
            case "CP949": return Charset.forName("x-windows-949");
            case "CP950": return Charset.forName("Big5");
            case "CP1252": return Charset.forName("windows-1252");
            default: return Charset.forName(name);
        }
    }

    public static byte[] convertText(byte[] input, String from, String to) {
        try {
            ByteBuffer bytes = charset(to).newEncoder().encode(
                    charset(from).newDecoder().decode(ByteBuffer.wrap(input)));
            byte[] result = new byte[bytes.remaining()];
            bytes.get(result);
            return result;
        } catch (IllegalArgumentException | CharacterCodingException invalid) {
            return null;
        }
    }

    private static void copy(InputStream in, OutputStream out) throws IOException {
        if (in == null || out == null) throw new IOException("Document provider is unavailable");
        byte[] buffer = new byte[65536];
        for (int n; (n = in.read(buffer)) >= 0;) out.write(buffer, 0, n);
    }

    @Override
    public void startActivityForResult(Intent request, int code) {
        String action = request.getAction();
        if (Intent.ACTION_OPEN_DOCUMENT.equals(action) || Intent.ACTION_CREATE_DOCUMENT.equals(action)) {
            pending.put(code, Intent.ACTION_CREATE_DOCUMENT.equals(action));
        }
        super.startActivityForResult(request, code);
    }

    // SDL's Android file dialog does not handle directory selection. Keep
    // the read grant scoped to the user's document tree, never a raw path.
    public void chooseCspFolder(boolean materials, String locale) {
        cspSelection = null;
        runOnUiThread(() -> {
            pickingMaterials = materials;
            cspLocale = locale;
            try {
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                        .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION),
                        CSP_DIRECTORY);
            } catch (RuntimeException unavailable) {
                cspSelection = new byte[]{'-'};
            }
        });
    }

    public byte[] pickedCspFolder() {
        byte[] result = cspSelection;
        if (result != null) cspSelection = null;
        return result;
    }

    // Match a literal child by its display name. Document IDs are opaque
    // and may not have any relationship to the provider's visible paths.
    private String cspChild(Uri tree, String parent, String path) throws IOException {
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, OpenableColumns.DISPLAY_NAME};
        for (String part : path.split("/")) {
            if (part.isEmpty() || part.equals(".") || part.equals("..") || part.indexOf('\\') >= 0)
                throw new IOException("Invalid CSP path");
            Uri uri = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent);
            String found = null;
            try (Cursor c = getContentResolver().query(uri, columns, null, null, null)) {
                if (c == null) return null;
                while (c.moveToNext()) {
                    if (!part.equals(c.getString(1))) continue;
                    if (found != null) throw new IOException("Ambiguous CSP member");
                    found = c.getString(0);
                }
            }
            if (found == null) return null;
            parent = found;
        }
        return parent;
    }

    private void copyCsp(Uri tree, String id, OutputStream out) throws IOException {
        Uri file = DocumentsContract.buildDocumentUriUsingTree(tree, id);
        try (InputStream in = getContentResolver().openInputStream(file)) {
            if (in == null) throw new IOException("CSP file unavailable");
            int capacity = 128 * 1024 * 1024;
            byte[] block = new byte[65536];
            for (int n; (n = in.read(block)) >= 0;) {
                if (n > capacity) throw new IOException("CSP file too large");
                capacity -= n;
                out.write(block, 0, n);
            }
        }
    }

    private String cspDatabase(Uri tree, String root) throws IOException {
        final String name = "EditImageTool.todb";
        for (String path : new String[]{name, "Tool/" + name, "CLIPStudioPaintVer1_5_0/Tool/" + name,
                "CELSYS/CLIPStudioPaintVer1_5_0/Tool/" + name}) {
            String file = cspChild(tree, root, path);
            if (file != null) return file;
        }
        for (String folder : new String[]{"App/Settings/PAINT/Tool", "Settings/PAINT/Tool", "PAINT/Tool", "Tool", ""}) {
            String tool = folder.isEmpty() ? root : cspChild(tree, root, folder);
            if (tool == null) continue;
            for (String lang : new String[]{cspLocale, "english", "japanese", "chinese_sc", "chinese_tc", "other"}) {
                String file = cspChild(tree, tool, lang + "/" + name);
                if (file != null) return file;
            }
        }
        throw new IOException("Missing EditImageTool.todb");
    }

    private File connectCspTree(Uri tree) throws IOException {
        String id = DocumentsContract.getTreeDocumentId(tree);
        File folder = new File(getFilesDir(), pickingMaterials ? "CSP/Material" : "CSP/Catalog");
        Files.createDirectories(folder.toPath());
        if (!pickingMaterials) {
            String database = cspDatabase(tree, id);
            AtomicFile local = new AtomicFile(new File(folder, "EditImageTool.todb"));
            FileOutputStream out = local.startWrite();
            try {
                copyCsp(tree, database, out);
                local.finishWrite(out);
            } catch (IOException | RuntimeException error) {
                local.failWrite(out);
                throw error;
            }
        }
        File materials = pickingMaterials ? folder : new File(folder, "Material");
        String source = null;
        for (String sub : new String[]{"CLIPStudioCommon/Material", "CLIPStudio/Common/Material", "Common/Material", "Material"}) {
            source = cspChild(tree, id, sub);
            if (source != null) break;
        }
        if (source == null && pickingMaterials) source = id;
        String key = materials.getAbsolutePath();
        var prefs = getSharedPreferences("csp-sources", MODE_PRIVATE);
        String previous = prefs.getString(key, null);
        String label = id;
        if (id.startsWith("primary:")) {
            label = id.substring("primary:".length());
        } else {
            try {
                label = filename(DocumentsContract.buildDocumentUriUsingTree(tree, id));
            } catch (IOException | RuntimeException ignored) {
                // Some providers only expose the tree identifier.
            }
        }
        prefs.edit().putString(pickingMaterials ? "materialTitle" : "toolTitle", label).apply();
        if (source != null) {
            Files.createDirectories(materials.toPath());
            try {
                getContentResolver().takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (SecurityException transientGrant) {
                // Some cloud providers only allow a grant for this session.
            }
            prefs.edit().putString(key, tree.toString()).putString(key + "/id", source).apply();
        } else {
            prefs.edit().remove(key).remove(key + "/id").apply();
        }
        if (previous != null && !prefs.getAll().containsValue(previous)) {
            try {
                getContentResolver().releasePersistableUriPermission(Uri.parse(previous),
                        Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (SecurityException ignored) {
                // The old provider may only have supplied a transient grant.
            }
        }
        return folder;
    }

    public byte[] cspFolderTitle(boolean materials) {
        return getSharedPreferences("csp-sources", MODE_PRIVATE)
                .getString(materials ? "materialTitle" : "toolTitle", "").getBytes(StandardCharsets.UTF_8);
    }

    // The importer owns the returned descriptor. A provider may supply a
    // pipe. Read sequentially without allocating a second copy on the JVM.
    public int openCspMaterial(String root, String relative) {
        var prefs = getSharedPreferences("csp-sources", MODE_PRIVATE);
        String access = prefs.getString(root, null);
        String base = prefs.getString(root + "/id", null);
        if (access == null || base == null) return -1;
        try {
            Uri tree = Uri.parse(access);
            String file = cspChild(tree, base, relative);
            if (file == null) return -1;
            Uri member = DocumentsContract.buildDocumentUriUsingTree(tree, file);
            try (var descriptor = getContentResolver().openFileDescriptor(member, "r")) {
                return descriptor == null ? -1 : descriptor.detachFd();
            }
        } catch (IOException | RuntimeException error) {
            return -1;
        }
    }

    // Files and the system photo picker grant read access only to the chosen
    // items. Copy into the current card's leased directory off the UI thread.
    private static final int PICK_IMAGES = 0x5356;
    private final class ImageTarget {
        final File base;
        final boolean multiple, folders, images;
        volatile android.graphics.RectF area;
        private volatile boolean loading;
        private String state;
        ImageTarget(File folder, boolean multi, boolean dirs, boolean pictures) {
            base = folder;
            multiple = multi;
            folders = dirs;
            images = pictures;
        }
        synchronized void location(String text) {
            if (!loading) state = text;
        }
        synchronized void finish(String text) {
            loading = true;
            state = text;
        }
        synchronized byte[] poll() {
            String event = state;
            if (event == null) return null;
            state = null;
            if (event.startsWith("[")) loading = false;
            return event.getBytes(StandardCharsets.UTF_8);
        }
        boolean drag(android.view.View view, android.view.DragEvent event) {
            boolean over = area.contains(event.getX()/Math.max(1,view.getWidth()),
                                         event.getY()/Math.max(1,view.getHeight()));
            switch (event.getAction()) {
                case android.view.DragEvent.ACTION_DRAG_STARTED:
                    if (event.getClipDescription() == null || loading) return false;
                    location("enter");
                    return true;
                case android.view.DragEvent.ACTION_DRAG_ENTERED:
                case android.view.DragEvent.ACTION_DRAG_LOCATION:
                    location(over ? "over" : "enter");
                    return true;
                case android.view.DragEvent.ACTION_DRAG_EXITED:
                case android.view.DragEvent.ACTION_DRAG_ENDED:
                    location("leave");
                    return true;
                case android.view.DragEvent.ACTION_DROP:
                    if (!over || event.getClipData() == null || loading) return false;
                    var grant = requestDragAndDropPermissions(event);
                    receive(event.getClipData(), grant);
                    return true;
                default: return false;
            }
        }
        void receive(android.content.ClipData clip, android.view.DragAndDropPermissions grant) {
            finish("loading");
            new Thread(() -> {
                var result = new org.json.JSONArray();
                try {
                    if (clip == null || clip.getItemCount() == 0) {
                        finish("[]");
                        return;
                    }
                    // Reject the entire drop before opening any provider stream.
                    if (!multiple && clip.getItemCount() > 1) {
                        finish("[\"\",\"\"]");
                        return;
                    }
                    for (int i = 0; i < clip.getItemCount(); i++) {
                        Uri uri = clip.getItemAt(i).getUri();
                        try {
                            if (uri == null || !"content".equals(uri.getScheme()))
                                throw new IOException("Missing provider URI");
                            File group = Files.createTempDirectory(base.toPath(), "in-").toFile();
                            if (DocumentsContract.isTreeUri(uri) ||
                                DocumentsContract.Document.MIME_TYPE_DIR.equals(getContentResolver().getType(uri))) {
                                String id = DocumentsContract.isTreeUri(uri) ? DocumentsContract.getTreeDocumentId(uri)
                                                                            : DocumentsContract.getDocumentId(uri);
                                Uri root = DocumentsContract.isTreeUri(uri) ?
                                    DocumentsContract.buildDocumentUriUsingTree(uri, id) : uri;
                                File dir = new File(group, filename(root));
                                Files.createDirectory(dir.toPath());
                                if (folders) importTree(uri, id, dir);
                                result.put(dir.getAbsolutePath());
                            } else {
                                String name = filename(uri);
                                if (name.indexOf('.') < 0) {
                                    String type = getContentResolver().getType(uri);
                                    String ext = android.webkit.MimeTypeMap.getSingleton().getExtensionFromMimeType(type);
                                    if (ext != null && ext.matches("[a-zA-Z0-9]+")) name += "." + ext;
                                }
                                File file = new File(group, name);
                                readInto(uri, file);
                                result.put(file.getAbsolutePath());
                            }
                        } catch (IOException | RuntimeException failure) {
                            result.put("");
                        }
                    }
                    finish(result.toString());
                } finally {
                    if (grant != null) grant.release();
                }
            }, "STAR image import").start();
        }
        void readInto(Uri item, File destination) throws IOException {
            if (!destination.createNewFile()) throw new IOException("Duplicate provider item");
            try (InputStream in = getContentResolver().openInputStream(item);
                 OutputStream out = new FileOutputStream(destination)) {
                copy(in, out);
            }
        }
        void importTree(Uri tree, String root, File folder) throws IOException {
            var seen = new java.util.HashSet<String>();
            var work = new java.util.ArrayDeque<android.util.Pair<String, File>>();
            work.add(android.util.Pair.create(root, folder));
            String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, OpenableColumns.DISPLAY_NAME,
                                DocumentsContract.Document.COLUMN_MIME_TYPE};
            boolean viaTree = DocumentsContract.isTreeUri(tree);
            while (!work.isEmpty()) {
                var parent = work.remove();
                if (!seen.add(parent.first)) throw new IOException("Cycle in provider folder");
                Uri children = viaTree ? DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent.first)
                                       : DocumentsContract.buildChildDocumentsUri(tree.getAuthority(), parent.first);
                try (Cursor c = getContentResolver().query(children, columns, null, null, null)) {
                    if (c == null) throw new IOException("Cannot list folder");
                    while (c.moveToNext()) {
                        String id = c.getString(0), name = checkedName(c.getString(1));
                        String mime = c.getString(2);
                        File target = new File(parent.second, name);
                        if (DocumentsContract.Document.MIME_TYPE_DIR.equals(mime)) {
                            Files.createDirectory(target.toPath());
                            work.add(android.util.Pair.create(id, target));
                        } else if (!images || (mime != null && mime.startsWith("image/")) ||
                                name.matches("(?i).+\\.(clip|cel|dga|psd|psb|tga|tiff?|jpe?g|png|bmp|dib|exr|heif|heic|webp|avif|gif|jp2|jxl|sgi|pic|rla)")) {
                            Uri child = viaTree ? DocumentsContract.buildDocumentUriUsingTree(tree, id)
                                                : DocumentsContract.buildDocumentUri(tree.getAuthority(), id);
                            readInto(child, target);
                        }
                    }
                }
            }
        }
    }
    private volatile ImageTarget imageTarget;
    private ImageTarget requestedImages;
    public void imageTarget(byte[] root, float left, float top, float right, float bottom,
                            boolean multiple, boolean folders, boolean images) {
        if (root.length == 0) {
            imageTarget = null;
            return;
        }
        File folder = new File(new String(root, StandardCharsets.UTF_8));
        ImageTarget current = imageTarget;
        if (current == null || !folder.equals(current.base))
            current = new ImageTarget(folder, multiple, folders, images);
        current.area = new android.graphics.RectF(left, top, right, bottom);
        imageTarget = current;
    }
    public byte[] pickedImages() {
        ImageTarget target = imageTarget;
        return target == null ? null : target.poll();
    }
    public void chooseImages(int kind) {
        ImageTarget target = imageTarget;
        if (target == null) throw new IllegalStateException("Missing image target");
        runOnUiThread(() -> {
            if (target != imageTarget) return;
            requestedImages = target;
            try {
                Intent pick;
                if (kind == 2) {
                    pick = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
                } else if (kind == 0 && android.os.Build.VERSION.SDK_INT >= 33) {
                    pick = new Intent(android.provider.MediaStore.ACTION_PICK_IMAGES).setType("image/*");
                    if (target.multiple) pick.putExtra(android.provider.MediaStore.EXTRA_PICK_IMAGES_MAX,
                            android.provider.MediaStore.getPickImagesMaxLimit());
                } else {
                    pick = new Intent(kind == 0 ? Intent.ACTION_GET_CONTENT : Intent.ACTION_OPEN_DOCUMENT)
                            .addCategory(Intent.CATEGORY_OPENABLE)
                            .setType(kind == 0 ? "image/*" : "*/*")
                            .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, target.multiple);
                }
                super.startActivityForResult(pick.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION), PICK_IMAGES);
            } catch (android.content.ActivityNotFoundException missing) {
                try {
                    super.startActivityForResult(new Intent(Intent.ACTION_GET_CONTENT)
                        .setType(kind == 0 ? "image/*" : "*/*")
                        .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, target.multiple), PICK_IMAGES);
                } catch (RuntimeException unavailable) {
                    target.finish("[\"\"]");
                    requestedImages = null;
                }
            } catch (RuntimeException unavailable) {
                target.finish("[\"\"]");
                requestedImages = null;
            }
        });
    }

    private static String checkedName(String name) throws IOException {
        if (name != null && !name.isEmpty() && !name.equals(".") && !name.equals("..") &&
            name.indexOf('/') < 0 && name.indexOf('\\') < 0 && name.indexOf('\0') < 0) return name;
        throw new IOException("Invalid provider name");
    }

    private String filename(Uri uri) throws IOException {
        try (Cursor c = getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst() && !c.isNull(0)) {
                return checkedName(c.getString(0));
            }
        }
        throw new IOException("Invalid document name");
    }

    // The picker grants access only to the chosen output. Never replace the
    // editable source or send an application path to another app.
    public void exportProject(byte[] path, byte[] success, byte[] failure) {
        runOnUiThread(() -> {
            if (selectedProject != null || isFinishing() || isDestroyed()) return;
            copiedMessage = new String(success, StandardCharsets.UTF_8);
            failedMessage = new String(failure, StandardCharsets.UTF_8);
            try {
                File file = new File(new String(path, StandardCharsets.UTF_8)).getCanonicalFile();
                File docs = new File(getFilesDir(), "Documents").getCanonicalFile();
                if (!file.toPath().startsWith(docs.toPath()) || !file.isFile()) throw new IOException();
                selectedProject = file;
                Intent picker = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                        .addCategory(Intent.CATEGORY_OPENABLE)
                        .setType("application/octet-stream")
                        .putExtra(Intent.EXTRA_TITLE, file.getName());
                super.startActivityForResult(picker, EXPORT_PROJECT);
            } catch (IOException | SecurityException | android.content.ActivityNotFoundException e) {
                selectedProject = null;
                Toast.makeText(this, failedMessage, Toast.LENGTH_LONG).show();
            }
        });
    }

    private void finishExport(File file, Uri destination, String success, String failure) {
        new Thread(() -> {
            boolean ok = false;
            try (InputStream in = Files.newInputStream(file.toPath());
                 OutputStream out = getContentResolver().openOutputStream(destination, "wt")) {
                copy(in, out);
                ok = true;
            } catch (IOException | SecurityException error) {
                ok = false;
            }
            String text = ok ? success : failure;
            runOnUiThread(() -> Toast.makeText(this, text, Toast.LENGTH_LONG).show());
        }, "STAR export project").start();
    }

    // SDL passes content URIs to its native client. STAR needs random access
    // and atomic sibling writes. Give each import an independent local copy.
    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        Uri uri = data == null ? null : data.getData();
        if (code == PICK_IMAGES) {
            ImageTarget target = requestedImages;
            requestedImages = null;
            if (target != null && target == imageTarget) {
                android.content.ClipData items = result == RESULT_OK && data != null ? data.getClipData() : null;
                if (result == RESULT_OK && items == null && uri != null)
                    items = android.content.ClipData.newRawUri("", uri);
                if (items == null) target.finish("[]");
                else target.receive(items, null);
            }
            return;
        }
        if (code == CSP_DIRECTORY) {
            if (result != RESULT_OK || uri == null || !"content".equals(uri.getScheme())) {
                cspSelection = new byte[0];
            } else {
                new Thread(() -> {
                    try {
                        cspSelection = connectCspTree(uri).getAbsolutePath().getBytes(StandardCharsets.UTF_8);
                    } catch (IOException | RuntimeException error) {
                        cspSelection = new byte[]{'-'};
                    }
                }, "STAR CSP folder").start();
            }
            return;
        }
        if (code == EXPORT_PROJECT && selectedProject != null) {
            File file = selectedProject;
            selectedProject = null;
            if (result == RESULT_OK && uri != null && "content".equals(uri.getScheme()))
                finishExport(file, uri, copiedMessage, failedMessage);
            return;
        }
        Boolean writing = pending.remove(code);
        if (writing == null || result != RESULT_OK || uri == null || !"content".equals(uri.getScheme())) {
            super.onActivityResult(code, result, data);
            return;
        }
        new Thread(() -> {
            try {
                File base = new File(getFilesDir(), writing ? "Documents/Exports" : "Documents/Imports");
                Files.createDirectories(base.toPath());
                File dir = Files.createTempDirectory(base.toPath(), "item-").toFile();
                File local = new File(dir, filename(uri));
                if (!writing) {
                    try (InputStream in = getContentResolver().openInputStream(uri);
                         OutputStream out = new FileOutputStream(local)) {
                        copy(in, out);
                    } catch (IOException | SecurityException failure) {
                        local.delete();
                        dir.delete();
                        throw failure;
                    }
                }
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    if (writing) exportWhenReady(uri, local);
                    super.onActivityResult(code, RESULT_OK, new Intent().setData(Uri.parse(local.getPath())));
                });
            } catch (IOException | SecurityException failure) {
                runOnUiThread(() -> {
                    if (isFinishing() || isDestroyed()) return;
                    Toast.makeText(this, android.R.string.cancel, Toast.LENGTH_SHORT).show();
                    super.onActivityResult(code, RESULT_CANCELED, null);
                });
            }
        }, "STAR document import").start();
    }

    private void exportWhenReady(Uri uri, File local) {
        // Atomic saves rename a completed temporary file into this directory.
        FileObserver observer = new FileObserver(local.getParentFile(), FileObserver.MOVED_TO | FileObserver.CLOSE_WRITE) {
            @Override
            public void onEvent(int event, String path) {
                if (!local.getName().equals(path) || !local.isFile()) return;
                stopWatching();
                runOnUiThread(() -> exports.remove(local.getPath()));
                new Thread(() -> {
                    try (InputStream in = Files.newInputStream(local.toPath());
                         OutputStream out = getContentResolver().openOutputStream(uri, "wt")) {
                        copy(in, out);
                    } catch (IOException | SecurityException failure) {
                        // Keep the recoverable file in Documents/Exports on provider failure.
                        runOnUiThread(() -> Toast.makeText(StarActivity.this,
                                local.getAbsolutePath(), Toast.LENGTH_LONG).show());
                    }
                }, "STAR document export").start();
            }
        };
        exports.put(local.getPath(), observer);
        observer.startWatching();
    }

    @Override
    protected void onDestroy() {
        for (FileObserver observer : exports.values()) observer.stopWatching();
        exports.clear();
        super.onDestroy();
    }
}
