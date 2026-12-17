Header OpenGL ES 3.0 chinh thuc tu Khronos registry (https://registry.khronos.org/OpenGL/api/GLES3/,
https://registry.khronos.org/EGL/api/KHR/khrplatform.h), giay phep MIT (xem dau moi file).
Vendored de backend GLES3 build duoc tren desktop (Windows/Linux khong co header GLES). Backend tu nap ham qua
getProcAddress (GL_GLES_PROTOTYPES 0), khong link libGLESv3 truc tiep.
