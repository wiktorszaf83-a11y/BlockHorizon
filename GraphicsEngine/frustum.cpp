#include "frustum.hpp"
#include <SFML/OpenGL.hpp>

void Frustum::calculateFrustum() {
    float proj[16];
    float modl[16];
    float clip[16];

    // Pobieramy aktualne macierze kamery z OpenGL
    glGetFloatv(GL_PROJECTION_MATRIX, proj);
    glGetFloatv(GL_MODELVIEW_MATRIX, modl);

    // Mnożenie macierzy (ModelView * Projection) = Clip Matrix
    for (int i = 0; i < 4; i++) {
        clip[i * 4 + 0] = modl[i * 4 + 0] * proj[0] + modl[i * 4 + 1] * proj[4] + modl[i * 4 + 2] * proj[8] + modl[i * 4 + 3] * proj[12];
        clip[i * 4 + 1] = modl[i * 4 + 0] * proj[1] + modl[i * 4 + 1] * proj[5] + modl[i * 4 + 2] * proj[9] + modl[i * 4 + 3] * proj[13];
        clip[i * 4 + 2] = modl[i * 4 + 0] * proj[2] + modl[i * 4 + 1] * proj[6] + modl[i * 4 + 2] * proj[10] + modl[i * 4 + 3] * proj[14];
        clip[i * 4 + 3] = modl[i * 4 + 0] * proj[3] + modl[i * 4 + 1] * proj[7] + modl[i * 4 + 2] * proj[11] + modl[i * 4 + 3] * proj[15];
    }

    // Wyciągamy 6 płaszczyzn z Clip Matrix
    // Prawa
    planes[0] = { clip[3] - clip[0], clip[7] - clip[4], clip[11] - clip[8], clip[15] - clip[12] };
    // Lewa
    planes[1] = { clip[3] + clip[0], clip[7] + clip[4], clip[11] + clip[8], clip[15] + clip[12] };
    // Dół
    planes[2] = { clip[3] + clip[1], clip[7] + clip[5], clip[11] + clip[9], clip[15] + clip[13] };
    // Góra
    planes[3] = { clip[3] - clip[1], clip[7] - clip[5], clip[11] - clip[9], clip[15] - clip[13] };
    // Tył (Far)
    planes[4] = { clip[3] - clip[2], clip[7] - clip[6], clip[11] - clip[10], clip[15] - clip[14] };
    // Przód (Near)
    planes[5] = { clip[3] + clip[2], clip[7] + clip[6], clip[11] + clip[10], clip[15] + clip[14] };

    // Normalizujemy wszystkie płaszczyzny
    for (int i = 0; i < 6; i++) {
        planes[i].normalize();
    }
}

bool Frustum::isSphereInFrustum(float x, float y, float z, float radius) const {
    // Jeśli punkt leży dalej "za" płaszczyzną niż wynosi jego promień, jest niewidoczny
    for (int i = 0; i < 6; i++) {
        if (planes[i].distanceToPoint(x, y, z) < -radius) {
            return false;
        }
    }
    return true; // Widzimy go!
}