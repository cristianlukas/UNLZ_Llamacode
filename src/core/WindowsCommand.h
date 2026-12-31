#pragma once

#include <QString>

// Argumentos nativos para `cmd` que corren `command` tal cual. Pasarlo como argumento
// normal escapa las comillas (\") y `/c` a secas saca la primera y la última: con una
// ruta entre comillas ("C:\Mis cosas\python.exe" "srv.py") no arrancaba nada.
// Con /s sólo se quitan las que se agregan acá.
inline QString windowsCmdArguments(const QString &command)
{
    return QStringLiteral("/s /c \"") + command + QLatin1Char('"');
}
