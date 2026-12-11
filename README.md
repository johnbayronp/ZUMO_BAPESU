# ZUMO_BAPESU


Mini zumos desarrollados por bluelab y bapesu 

  - Version Psp Controller

        

  - Version RC Phone with app blueetooth
            
        // Zumo RC controlado desde Android con la app "Bluetooth RC Controller"
        // + página de configuración por WiFi
        // Blubelab · Bapesu — design by John Perez - Jayden
        // Placa: esp32 -> ESP32 Dev Module (core esp32 3.x; también compila con 2.x)
        //
        // Emparejar: en el celular, Ajustes > Bluetooth > "Zumo_RC_bapesu".
        // Después, en la app: engranaje > "Connect to car" > Zumo_RC_bapesu.
        //
        // CONFIGURACIÓN POR WIFI:
        //   1. Conéctate a la red "Zumo_RC" con la clave "zumo1234"
        //   2. Abre http://192.168.4.1 en el navegador
        //   3. Cambia lo que necesites y pulsa "Guardar". Queda guardado aunque apagues el robot.
        //   Los ajustes de motores (invertir, intercambiar, compensación) son los mismos
        //   que usa el sketch del mando PS5 (zumo_RC.ino), así que la calibración se comparte.
        //
        // Comandos que manda la app:
        //   F adelante   B atrás   L izquierda   R derecha   S parar
        //   G adelante-izq   I adelante-der   H atrás-izq   J atrás-der
        //   Al soltar una flecha manda S. Cada comando termina en '\n'.
        //   Botones extra: X Y Z W U V 1 2 3 4 (se asignan a funciones desde la página WiFi)
