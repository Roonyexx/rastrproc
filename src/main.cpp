// main.cpp - Image Editor with ImGui and OpenGL
#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#include <iostream>
#include <vector>
#include <algorithm>
#include <cmath>

const char* filepath = "assets/sadcat.jpg";

struct Image {
    std::vector<unsigned char> data;
    int width = 0;
    int height = 0;
    int channels = 0;

    
    void copyFrom(const Image& other) {
        width = other.width;
        height = other.height;
        channels = other.channels;
        data = other.data;
    }
};

struct Histogram {
    int values[256] = {0};
    int maxValue = 0;
    
    void calculate(const Image& img, int x1 = -1, int y1 = -1, int x2 = -1, int y2 = -1) {
        std::fill(values, values + 256, 0);
        maxValue = 0;
        
        
        if (x1 < 0) x1 = 0;
        if (y1 < 0) y1 = 0;
        if (x2 < 0) x2 = img.width;
        if (y2 < 0) y2 = img.height;
        
        x1 = std::max(0, std::min(x1, img.width - 1));
        y1 = std::max(0, std::min(y1, img.height - 1));
        x2 = std::max(0, std::min(x2, img.width));
        y2 = std::max(0, std::min(y2, img.height));
        
        for (int y = y1; y < y2; y++) {
            for (int x = x1; x < x2; x++) {
                int idx = (y * img.width + x) * img.channels;
                int brightness = calculateBrightness(
                    img.data[idx],
                    img.data[idx + 1],
                    img.data[idx + 2]
                );
                values[brightness]++;
                if (values[brightness] > maxValue) {
                    maxValue = values[brightness];
                }
            }
        }
    }
    
    static int calculateBrightness(unsigned char r, unsigned char g, unsigned char b) {
        return static_cast<int>(0.299f * r + 0.5876f * g + 0.114f * b);
    }
};

struct Selection {
    bool active = false;
    int x = 0, y = 0, width = 0, height = 0;
    
    bool contains(int px, int py) const {
        if (!active) return true;
        return px >= x && px < x + width && py >= y && py < y + height;
    }
    
    void normalize() {
        if (width < 0) {
            x += width;
            width = -width;
        }
        if (height < 0) {
            y += height;
            height = -height;
        }
    }
};

class ImageEditor {
private:
    Image baseImage;
    Image workingImage;
    Histogram histogram;
    Selection selection;
    
    GLuint textureID = 0;
    int brightness = 0;
    float contrast = 1.0f;
    int binThreshold = 128;
    
    enum BinarizationMethod { FIXED, OTSU, MEAN };
    BinarizationMethod binMethod = FIXED;
    
    bool isSelecting = false;
    int selectStartX = 0;
    int selectStartY = 0;
    bool wasMousePressed = false;
    
    float quadWidth = 1.0f;
    float quadHeight = 1.0f;
    
    unsigned char clamp(int value) {
        return static_cast<unsigned char>(std::max(0, std::min(255, value)));
    }
    
    float getOtsuDispersion(int k, int pixelsNumber) {
        float w0 = 0, m0 = 0;
        
        for (int i = 0; i <= k; i++) {
            float pi = static_cast<float>(histogram.values[i]) / pixelsNumber;
            w0 += pi;
            m0 += i * pi;
        }
        
        if (w0 == 0) return 0;
        m0 /= w0;
        
        float w1 = 1.0f - w0;
        if (w1 == 0) return 0;
        
        float m1 = 0;
        for (int i = k + 1; i < 256; i++) {
            float pi = static_cast<float>(histogram.values[i]) / pixelsNumber;
            m1 += i * pi;
        }
        m1 /= w1;
        
        return w0 * w1 * (m1 - m0) * (m1 - m0);
    }
    
    void updateHistogram() {
        if (selection.active) {
            histogram.calculate(workingImage, 
                selection.x, selection.y, 
                selection.x + selection.width, 
                selection.y + selection.height);
        } else {
            histogram.calculate(workingImage);
        }
    }
    
    bool screenToImage(int windowWidth, int windowHeight, double mouseX, double mouseY, int& imgX, int& imgY) {
        
        float ndcX = static_cast<float>(mouseX / windowWidth) * 2.0f - 1.0f;
        float ndcY = 1.0f - static_cast<float>(mouseY / windowHeight) * 2.0f;
        
        if (ndcX < -quadWidth || ndcX > quadWidth || 
            ndcY < -quadHeight || ndcY > quadHeight) {
            return false;
        }
        
        float texX = (ndcX + quadWidth) / (2.0f * quadWidth);
        float texY = (quadHeight - ndcY) / (2.0f * quadHeight);
        
        imgX = static_cast<int>(texX * workingImage.width);
        imgY = static_cast<int>(texY * workingImage.height);
        
        imgX = std::max(0, std::min(imgX, workingImage.width - 1));
        imgY = std::max(0, std::min(imgY, workingImage.height - 1));
        
        return true;
    }
    
    void commitChanges() {
        baseImage.copyFrom(workingImage);
        brightness = 0;
        contrast = 1.0f;
    }
    
public:
    ~ImageEditor() {
        if (textureID) glDeleteTextures(1, &textureID);
    }
    
    bool loadImage(const char* filename) {
        int w, h, ch;
        unsigned char* img_data = stbi_load(filename, &w, &h, &ch, 0);
        
        if (!img_data) {
            std::cerr << "Ошибка загрузки: " << filename << std::endl;
            return false;
        }
        
        baseImage.width = w;
        baseImage.height = h;
        baseImage.channels = ch;
        
        if (ch == 3 || ch == 4) {
            baseImage.data.assign(img_data, img_data + w * h * ch);
        } else {
            baseImage.data.resize(w * h * 3);
            for (int i = 0; i < w * h; i++) {
                baseImage.data[i * 3] = img_data[i];
                baseImage.data[i * 3 + 1] = img_data[i];
                baseImage.data[i * 3 + 2] = img_data[i];
            }
            baseImage.channels = 3;
        }
        
        stbi_image_free(img_data);
        
        workingImage.copyFrom(baseImage);
        updateTexture();
        selection.active = false;
        updateHistogram();
        
        return true;
    }
    
    void updateTexture() {
        if (textureID == 0) {
            glGenTextures(1, &textureID);
        }
        
        glBindTexture(GL_TEXTURE_2D, textureID);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        
        GLenum format = (workingImage.channels == 4) ? GL_RGBA : GL_RGB;
        glTexImage2D(GL_TEXTURE_2D, 0, format, workingImage.width, workingImage.height,
                     0, format, GL_UNSIGNED_BYTE, workingImage.data.data());
    }
    
    void applyBrightnessContrast() {
        workingImage.copyFrom(baseImage);
        
        float avgR = 0, avgG = 0, avgB = 0;
        int pixelCount = 0;
        
        for (int y = 0; y < baseImage.height; y++) {
            for (int x = 0; x < baseImage.width; x++) {
                if (!selection.contains(x, y)) continue;
                
                int idx = (y * baseImage.width + x) * baseImage.channels;
                avgR += baseImage.data[idx];
                avgG += baseImage.data[idx + 1];
                avgB += baseImage.data[idx + 2];
                pixelCount++;
            }
        }
        
        if (pixelCount > 0) {
            avgR /= pixelCount;
            avgG /= pixelCount;
            avgB /= pixelCount;
        }
        
        for (int y = 0; y < baseImage.height; y++) {
            for (int x = 0; x < baseImage.width; x++) {
                if (!selection.contains(x, y)) continue;
                
                int idx = (y * baseImage.width + x) * baseImage.channels;
                
                int newR = clamp(static_cast<int>(contrast * (baseImage.data[idx] - avgR) + avgR) + brightness);
                int newG = clamp(static_cast<int>(contrast * (baseImage.data[idx + 1] - avgG) + avgG) + brightness);
                int newB = clamp(static_cast<int>(contrast * (baseImage.data[idx + 2] - avgB) + avgB) + brightness);
                
                workingImage.data[idx] = newR;
                workingImage.data[idx + 1] = newG;
                workingImage.data[idx + 2] = newB;
            }
        }
        
        updateTexture();
        updateHistogram();
    }
    
    void applyGrayscale() {
        workingImage.copyFrom(baseImage);
        
        for (int y = 0; y < baseImage.height; y++) {
            for (int x = 0; x < baseImage.width; x++) {
                if (!selection.contains(x, y)) continue;
                
                int idx = (y * baseImage.width + x) * baseImage.channels;
                int gray = Histogram::calculateBrightness(
                    baseImage.data[idx],
                    baseImage.data[idx + 1],
                    baseImage.data[idx + 2]
                );
                
                workingImage.data[idx] = gray;
                workingImage.data[idx + 1] = gray;
                workingImage.data[idx + 2] = gray;
            }
        }
        
        updateTexture();
        updateHistogram();
    }
    
    void applyNegative() {
        
        workingImage.copyFrom(baseImage);
        
        for (int y = 0; y < baseImage.height; y++) {
            for (int x = 0; x < baseImage.width; x++) {
                if (!selection.contains(x, y)) continue;
                
                int idx = (y * baseImage.width + x) * baseImage.channels;
                
                workingImage.data[idx] = 255 - baseImage.data[idx];
                workingImage.data[idx + 1] = 255 - baseImage.data[idx + 1];
                workingImage.data[idx + 2] = 255 - baseImage.data[idx + 2];
            }
        }
        
        updateTexture();
        updateHistogram();
    }
    
    void calculateOtsuThreshold() {
        
        if (selection.active) {
            histogram.calculate(baseImage, 
                selection.x, selection.y, 
                selection.x + selection.width, 
                selection.y + selection.height);
        } else {
            histogram.calculate(baseImage);
        }
        
        int pixelsNumber = selection.active ? 
            (selection.width * selection.height) : 
            (baseImage.width * baseImage.height);
        
        float maxDispersion = 0;
        for (int k = 0; k < 256; k++) {
            float dispersion = getOtsuDispersion(k, pixelsNumber);
            if (dispersion > maxDispersion) {
                maxDispersion = dispersion;
                binThreshold = k;
            }
        }
    }
    
    void calculateMeanThreshold() {
        
        if (selection.active) {
            histogram.calculate(baseImage, 
                selection.x, selection.y, 
                selection.x + selection.width, 
                selection.y + selection.height);
        } else {
            histogram.calculate(baseImage);
        }
        
        long long sum = 0;
        long long count = 0;
        
        for (int i = 0; i < 256; i++) {
            sum += static_cast<long long>(i) * histogram.values[i];
            count += histogram.values[i];
        }
        
        binThreshold = (count > 0) ? static_cast<int>(sum / count) : 128;
    }
    
    void applyBinarization() {
        applyGrayscale();
        
        for (int y = 0; y < workingImage.height; y++) {
            for (int x = 0; x < workingImage.width; x++) {
                if (!selection.contains(x, y)) continue;
                
                int idx = (y * workingImage.width + x) * workingImage.channels;
                unsigned char value = (workingImage.data[idx] <= binThreshold) ? 0 : 255;
                
                workingImage.data[idx] = value;
                workingImage.data[idx + 1] = value;
                workingImage.data[idx + 2] = value;
            }
        }
        
        updateTexture();
        updateHistogram();
    }
    
    void resetImage() {
        loadImage(filepath);
        brightness = 0;
        contrast = 1.0f;
        binThreshold = 128;
        updateTexture();
        updateHistogram();
    }
    
    void clearSelection() {
        commitChanges();
        selection.active = false;
        updateHistogram();
    }
    
    void handleMouseInput(GLFWwindow* window, int windowWidth, int windowHeight) {
        ImGuiIO& io = ImGui::GetIO();
        if (io.WantCaptureMouse) {
            wasMousePressed = false;
            return;
        }
        
        bool mousePressed = glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS;
        
        double mouseX, mouseY;
        glfwGetCursorPos(window, &mouseX, &mouseY);
        
        if (mousePressed && !wasMousePressed) {
            if (selection.active) {
                commitChanges();
            }
            
            int imgX, imgY;
            if (screenToImage(windowWidth, windowHeight, mouseX, mouseY, imgX, imgY)) {
                isSelecting = true;
                selectStartX = imgX;
                selectStartY = imgY;
                selection.active = true;
                selection.x = imgX;
                selection.y = imgY;
                selection.width = 0;
                selection.height = 0;
            }
        } else if (mousePressed && wasMousePressed) {
            if (isSelecting) {
                int imgX, imgY;
                if (screenToImage(windowWidth, windowHeight, mouseX, mouseY, imgX, imgY)) {
                    selection.width = imgX - selectStartX;
                    selection.height = imgY - selectStartY;
                }
            }
        } else if (!mousePressed && wasMousePressed) {
            if (isSelecting) {
                isSelecting = false;
                selection.normalize();
                if (selection.width < 2 || selection.height < 2) {
                    selection.active = false;
                }
                updateHistogram();
            }
        }
        
        wasMousePressed = mousePressed;
    }
    
    void renderImage(int windowWidth, int windowHeight) {
        glPushAttrib(GL_ALL_ATTRIB_BITS);
        glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
        
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, textureID);
        
        glMatrixMode(GL_PROJECTION);
        glPushMatrix();
        glLoadIdentity();
        glOrtho(-1.0, 1.0, -1.0, 1.0, -1.0, 1.0);
        
        glMatrixMode(GL_MODELVIEW);
        glPushMatrix();
        glLoadIdentity();
        
        float imgAspect = static_cast<float>(workingImage.width) / workingImage.height;
        float winAspect = static_cast<float>(windowWidth) / windowHeight;
        
        if (imgAspect > winAspect) {
            quadWidth = 1.0f;
            quadHeight = winAspect / imgAspect;
        } else {
            quadHeight = 1.0f;
            quadWidth = imgAspect / winAspect;
        }
        
        glColor3f(1.0f, 1.0f, 1.0f);
        glBegin(GL_QUADS);
            glTexCoord2f(0.0f, 1.0f); glVertex2f(-quadWidth, -quadHeight);
            glTexCoord2f(1.0f, 1.0f); glVertex2f( quadWidth, -quadHeight);
            glTexCoord2f(1.0f, 0.0f); glVertex2f( quadWidth,  quadHeight);
            glTexCoord2f(0.0f, 0.0f); glVertex2f(-quadWidth,  quadHeight);
        glEnd();
        
        glDisable(GL_TEXTURE_2D);
        
        if (selection.active || isSelecting) {
            Selection drawSel = selection;
            if (isSelecting) {
                drawSel.normalize();
            }
            
            float x1 = -quadWidth + (static_cast<float>(drawSel.x) / workingImage.width) * (2.0f * quadWidth);
            float y1 = quadHeight - (static_cast<float>(drawSel.y) / workingImage.height) * (2.0f * quadHeight);
            float x2 = -quadWidth + (static_cast<float>(drawSel.x + std::abs(drawSel.width)) / workingImage.width) * (2.0f * quadWidth);
            float y2 = quadHeight - (static_cast<float>(drawSel.y + std::abs(drawSel.height)) / workingImage.height) * (2.0f * quadHeight);
            
            glLineWidth(2.0f);
            glColor3f(0.0f, 1.0f, 1.0f);
            glBegin(GL_LINE_LOOP);
                glVertex2f(x1, y2);
                glVertex2f(x2, y2);
                glVertex2f(x2, y1);
                glVertex2f(x1, y1);
            glEnd();
        }
        
        glPopMatrix();
        glMatrixMode(GL_PROJECTION);
        glPopMatrix();
        glMatrixMode(GL_MODELVIEW);
        
        glPopClientAttrib();
        glPopAttrib();
    }
    
    void renderHistogram() {
        if (histogram.maxValue == 0) return;
        
        const char* title = selection.active ? 
            "Гистограмма яркости (выделенная область)" : 
            "Гистограмма яркости (всё изображение)";
        
        ImGui::Begin(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        
        float histogramData[256];
        for (int i = 0; i < 256; i++) {
            histogramData[i] = static_cast<float>(histogram.values[i]) / histogram.maxValue;
        }
        
        ImGui::PlotHistogram("##histogram", histogramData, 256, 0, nullptr, 0.0f, 1.0f, ImVec2(512, 200));
        ImGui::Text("Макс. значение: %d", histogram.maxValue);
        
        if (selection.active) {
            ImGui::Text("Область: (%d, %d) - (%d, %d)", 
                selection.x, selection.y, 
                selection.x + selection.width, 
                selection.y + selection.height);
        }
        
        ImGui::End();
    }
    
    void renderUI() {
        ImGui::Begin("Панель управления");
        
        ImGui::Text("Выделение:");
        
        if (selection.active) {
            ImGui::Text("Область: %dx%d пикселей", selection.width, selection.height);
            
            if (ImGui::Button("Применить изменения")) {
                commitChanges();
            }
            ImGui::SameLine();
            if (ImGui::Button("Сбросить выделение")) {
                clearSelection();
            }
        } else {
            ImGui::Text("Область не выбрана");
        }
        
        ImGui::Separator();
        ImGui::Text("Преобразования:");
        
        if (ImGui::SliderInt("Яркость", &brightness, -255, 255)) {
            applyBrightnessContrast();
        }
        
        if (ImGui::SliderFloat("Контрастность", &contrast, 0.0f, 5.0f)) {
            applyBrightnessContrast();
        }
        
        if (ImGui::Button("Применить яркость/контраст")) {
            applyBrightnessContrast();
        }
        
        ImGui::Separator();
        
        if (ImGui::Button("Оттенки серого")) {
            applyGrayscale();
        }
        
        if (ImGui::Button("Негатив")) {
            applyNegative();
        }
        
        ImGui::Separator();
        ImGui::Text("Бинаризация:");
        
        const char* methods[] = { "Фиксированный порог", "Метод Оцу", "Средний порог" };
        int currentMethod = static_cast<int>(binMethod);
        if (ImGui::Combo("Метод", &currentMethod, methods, 3)) {
            binMethod = static_cast<BinarizationMethod>(currentMethod);
            
            if (binMethod == OTSU) {
                calculateOtsuThreshold();
            } else if (binMethod == MEAN) {
                calculateMeanThreshold();
            }
        }
        
        if (binMethod == FIXED) {
            ImGui::SliderInt("Порог", &binThreshold, 0, 255);
        } else {
            ImGui::Text("Порог: %d", binThreshold);
        }
        
        if (ImGui::Button("Применить бинаризацию")) {
            if (binMethod == OTSU) {
                calculateOtsuThreshold();
            } else if (binMethod == MEAN) {
                calculateMeanThreshold();
            }
            applyBinarization();
        }
        
        ImGui::Separator();
        
        if (ImGui::Button("Сбросить изображение")) {
            resetImage();
        }
        
        ImGui::End();
        
        renderHistogram();
    }
};

int main() {
    if (!glfwInit()) {
        std::cerr << "Ошибка инициализации GLFW" << std::endl;
        return -1;
    }
    
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
    
    GLFWwindow* window = glfwCreateWindow(1600, 900, "мяу", nullptr, nullptr);
    if (!window) {
        std::cerr << "Ошибка создания окна" << std::endl;
        glfwTerminate();
        return -1;
    }
    
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
        std::cerr << "Ошибка инициализации GLAD" << std::endl;
        return -1;
    }
    
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    
    io.Fonts->AddFontFromFileTTF("C:/Windows/Fonts/arial.ttf", 16.0f, nullptr, 
                                  io.Fonts->GetGlyphRangesCyrillic());
    
    ImGui::StyleColorsDark();
    
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 110");
    
    ImageEditor editor;
    editor.loadImage(filepath);
    
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        
        editor.handleMouseInput(window, display_w, display_h);
        
        glViewport(0, 0, display_w, display_h);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        
        editor.renderImage(display_w, display_h);
        
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        
        editor.renderUI();
        
        ImGui::Render();
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        
        glfwSwapBuffers(window);
    }
    
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    
    glfwDestroyWindow(window);
    glfwTerminate();
    
    return 0;
}
