package com.xer.qrcodevision;

import android.graphics.Rect;
import android.os.SystemClock;
import android.util.Size;

import androidx.annotation.NonNull;
import androidx.appcompat.app.AppCompatActivity;
import androidx.camera.core.Camera;
import androidx.camera.core.CameraSelector;
import androidx.camera.core.FocusMeteringAction;
import androidx.camera.core.ImageAnalysis;
import androidx.camera.core.ImageCapture;
import androidx.camera.core.ImageCaptureException;
import androidx.camera.core.ImageProxy;
import androidx.camera.core.Preview;
import androidx.camera.core.UseCaseGroup;
import androidx.camera.core.ViewPort;
import androidx.camera.core.resolutionselector.ResolutionSelector;
import androidx.camera.core.resolutionselector.ResolutionStrategy;
import androidx.camera.lifecycle.ProcessCameraProvider;
import androidx.camera.view.PreviewView;
import androidx.core.content.ContextCompat;

import com.google.common.util.concurrent.ListenableFuture;
import com.xer.nativesdk.XerVision;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.util.concurrent.Executor;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Owns CameraX use cases only while the live scanner is in the foreground. */
final class ScanCamera {
    interface Listener {
        void onReady(boolean canCapture, boolean hasFlash);
        void onFrame(ScanFrame frame);
        void onCaptured(File photo);
        void onCameraError(int message);
    }

    private final AppCompatActivity activity;
    private final PreviewView view;
    private final Listener listener;
    private final Executor main;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private ProcessCameraProvider provider;
    private Camera camera;
    private ImageAnalysis analysis;
    private ImageCapture capture;
    private volatile int generation;
    private boolean takingPhoto;

    ScanCamera(AppCompatActivity activity, Listener listener) {
        this.activity = activity;
        this.listener = listener;
        main = ContextCompat.getMainExecutor(activity);
        view = activity.findViewById(R.id.previewView);
        view.setImplementationMode(PreviewView.ImplementationMode.COMPATIBLE);
        view.setScaleType(PreviewView.ScaleType.FILL_CENTER);
        view.setOnClickListener(v -> {
            if (camera == null || takingPhoto) return;
            var point = view.getMeteringPointFactory().createPoint(v.getWidth() / 2f, v.getHeight() / 2f);
            camera.getCameraControl().startFocusAndMetering(new FocusMeteringAction.Builder(point).build());
        });
    }

    void start(boolean document) {
        stop();
        int ticket = generation;
        ListenableFuture<ProcessCameraProvider> ready = ProcessCameraProvider.getInstance(activity);
        ready.addListener(() -> view.post(() -> {
            if (ticket != generation) return;
            try {
                provider = ready.get();
                bind(document);
            } catch (Exception error) {
                listener.onCameraError(R.string.no_camera);
            }
        }), main);
    }

    private void bind(boolean document) {
        ViewPort port = view.getViewPort();
        if (port == null) {
            listener.onCameraError(R.string.no_camera);
            return;
        }
        int rotation = view.getDisplay().getRotation();
        Preview preview = new Preview.Builder().setTargetRotation(rotation).build();
        preview.setSurfaceProvider(view.getSurfaceProvider());
        ResolutionStrategy strategy = new ResolutionStrategy(new Size(1280, 720),
                ResolutionStrategy.FALLBACK_RULE_CLOSEST_HIGHER_THEN_LOWER);
        analysis = new ImageAnalysis.Builder().setTargetRotation(rotation)
                .setResolutionSelector(new ResolutionSelector.Builder().setResolutionStrategy(strategy).build())
                .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST).build();
        capture = new ImageCapture.Builder().setTargetRotation(rotation)
                .setCaptureMode(ImageCapture.CAPTURE_MODE_MINIMIZE_LATENCY).build();
        try {
            UseCaseGroup group = new UseCaseGroup.Builder().setViewPort(port)
                    .addUseCase(preview).addUseCase(analysis).addUseCase(capture).build();
            camera = provider.bindToLifecycle(activity, CameraSelector.DEFAULT_BACK_CAMERA, group);
        } catch (IllegalArgumentException unsupported) {
            // Older devices may support only two concurrent streams.
            provider.unbindAll();
            capture = null;
            UseCaseGroup basic = new UseCaseGroup.Builder().setViewPort(port)
                    .addUseCase(preview).addUseCase(analysis).build();
            camera = provider.bindToLifecycle(activity, CameraSelector.DEFAULT_BACK_CAMERA, basic);
        }
        watch(document);
        listener.onReady(capture != null, camera.getCameraInfo().hasFlashUnit());
    }

    void watch(boolean document) {
        if (analysis == null || camera == null) return;
        int ticket = ++generation;
        analysis.setAnalyzer(worker, new ImageAnalysis.Analyzer() {
            private final XerVision.CameraStream stream = new XerVision.CameraStream(document);
            private long lastScan;

            @Override
            public void analyze(@NonNull ImageProxy image) {
                try {
                    long now = SystemClock.elapsedRealtime();
                    if (generation != ticket || now - lastScan < 120) return;
                    lastScan = now;
                    ImageProxy.PlaneProxy plane = image.getPlanes()[0];
                    Rect crop = image.getCropRect();
                    ByteBuffer buffer = plane.getBuffer().duplicate();
                    int row = plane.getRowStride(), pixel = plane.getPixelStride();
                    buffer.position(buffer.position() + crop.top * row + crop.left * pixel);
                    ScanFrame frame = new ScanFrame(stream.analyze(buffer, crop.width(), crop.height(),
                            row, pixel), image.getImageInfo().getRotationDegrees());
                    main.execute(() -> {
                        if (generation == ticket) listener.onFrame(frame);
                    });
                } catch (Exception error) {
                    main.execute(() -> {
                        if (generation == ticket) listener.onCameraError(R.string.analysis_failed);
                    });
                } finally {
                    image.close();
                }
            }
        });
    }

    void torch(boolean enabled) {
        if (camera == null) return;
        camera.getCameraControl().enableTorch(enabled);
    }

    void takePhoto() {
        if (capture == null || takingPhoto) return;
        final File file;
        try {
            file = File.createTempFile("mve_photo_", ".jpg", activity.getCacheDir());
        } catch (IOException error) {
            listener.onCameraError(R.string.capture_failed);
            return;
        }
        takingPhoto = true;
        int ticket = ++generation;
        analysis.clearAnalyzer();
        capture.takePicture(new ImageCapture.OutputFileOptions.Builder(file).build(), main,
                new ImageCapture.OnImageSavedCallback() {
                    @Override
                    public void onImageSaved(@NonNull ImageCapture.OutputFileResults result) {
                        if (ticket == generation) listener.onCaptured(file);
                        else file.delete();
                    }

                    @Override
                    public void onError(@NonNull ImageCaptureException error) {
                        file.delete();
                        if (ticket == generation) listener.onCameraError(R.string.capture_failed);
                    }
                });
    }

    void stop() {
        ++generation;
        takingPhoto = false;
        if (analysis != null) analysis.clearAnalyzer();
        if (provider != null) provider.unbindAll();
        analysis = null;
        camera = null;
        capture = null;
    }

    void close() {
        stop();
        worker.shutdown();
    }
}
