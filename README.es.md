# Captura

[English](README.md) | Español

**Captura** es un capturador de pantalla de código abierto para Windows. Sirve para tomar recortes rápidos, anotarlos y pegarlos en otras aplicaciones o guardarlos como PNG. Está escrito en C++20 con Win32, Direct2D, DirectComposition y GDI+.

Se puede usar para compartir una parte de la pantalla, guardar imágenes de un video, documentar errores o marcar detalles con el editor. El código está disponible para adaptar el selector, el editor y los atajos a tus preferencias.

## Por qué nació el proyecto

Al intentar tomar varias capturas seguidas de la misma pestaña del navegador, encontré un problema con el capturador nativo de Windows, ya que me permitía tomar una captura, pero si a los segundos quería tomar otra, el capturador no se activaba o no respondía. Para que volviera a capturar, debía cambiar de pestaña y volver a la anterior.

Esto me pasaba, por ejemplo, al sacar screenshots de distintos momentos de un video de YouTube. Por eso creé mi propio capturador, que fui mejorando con un editor, soporte para varios monitores y optimizaciones de rendimiento. No soy programador, lo hice con ayuda de IA.

Captura está pensado para facilitar las capturas consecutivas. No he determinado la causa del fallo, pero me ocurría en varios equipos.

## Funciones

- Recortes rectangulares, libres, de ventana, de una pantalla o de todo el escritorio.
- Editor con lápiz suavizado, resaltador, flechas, rectángulos, círculos y deshacer.
- Copia al portapapeles y guardado PNG en `Imágenes\Capturas`.
- Con el guardado activado, se puede pegar el PNG como archivo en el escritorio con `Ctrl + V`.
- Icono en la bandeja para abrir la carpeta, activar o desactivar el guardado y salir.

## Compilar

Requisitos: Windows 11 x64, Visual Studio o Visual Studio Build Tools con **Desarrollo para el escritorio con C++**, y un Windows SDK reciente.

1. Clona o descarga el repositorio.
2. Ejecuta `build.cmd` desde el directorio del proyecto.
3. Abre `build\captura.exe`.

El script localiza las herramientas de Visual Studio con `vswhere`. El ejecutable se genera localmente y no requiere privilegios de administrador.

## Atajos

Mientras Captura está abierto, `Win + Shift + S` abre su selector. Un gancho de teclado intercepta esa combinación en la sesión actual. Si no puede instalarse, la aplicación intenta usar `Ctrl + Shift + F12` como alternativa. Al salir, Windows vuelve a gestionar su atajo. Algunas aplicaciones elevadas pueden impedir la interceptación.

Para iniciar automáticamente con Windows, ejecuta `startup.ps1 -Action Install` desde PowerShell. Para quitar el acceso directo, usa `startup.ps1 -Action Remove`. La aplicación no se añade al inicio automáticamente.

## Desarrollo

El código principal está en `src/captura.cpp`. `app.manifest` define el nivel de ejecución. El selector toma una copia de la pantalla al activar una captura. Las imágenes se guardan localmente según la configuración de la bandeja.

Puedes modificar el código y redistribuirlo bajo la licencia MIT. Consulta [LICENSE](LICENSE).
