#include "opttext.h"
#include "events.h"
#include <stdio.h>
#include <string.h>

// Written for the port, in the words and the manner of the Enhanced Edition's menus (its option_msg_?.mes and
// r_menu_?.res, and its launcher's Italian and Spanish), which the pack's option.msg is made from.
// The Debug page and what is behind it stay in English, for reports. English, French, German, Italian, Spanish.
static const char* const T[][5] = {
	// the pages
	{ "Extra Options", "Options extra", "Extra-Optionen", "Opzioni extra", "Opciones extra" },
	{ "View camera, combat and extra options", "Afficher options supplémentaires", "Zusätzliche Optionen ansehen",
	  "Visualizza opzioni aggiuntive", "Ver opciones adicionales" },
	// Advanced Options
	{ "Graphics Preset", "Préréglage", "Grafikprofil", "Profilo grafico", "Perfil gráfico" },
	{ "Set all graphics options at once", "Régler toutes les options graphiques", "Alle Grafikoptionen einstellen",
	  "Imposta tutte le opzioni grafiche", "Ajustar todas las opciones gráficas" },
	{ "Performance", "Performances", "Leistung", "Performance", "Rendimiento" },
	{ "Balanced", "Équilibré", "Ausgewogen", "Bilanciato", "Equilibrado" },
	{ "Quality", "Qualité", "Qualität", "Qualità", "Calidad" },
	{ "Custom", "Personnalisé", "Eigene", "Personalizzato", "Personalizado" },
	{ "FPS Cap", "Limite d'IPS", "FPS-Limit", "Limite FPS", "Límite de FPS" },
	{ "Set maximum frame rate", "Régler nombre maximal d'images/s", "Maximale Bildrate einstellen",
	  "Imposta framerate massimo", "Ajustar la velocidad máxima de fotogramas" },
	{ "Shadow Quality", "Qualité des ombres", "Schattenqualität", "Qualità ombre", "Calidad de sombras" },
	{ "Set shadow edge softness", "Régler contour des ombres", "Schattenränder einstellen",
	  "Imposta contorno delle ombre", "Ajustar el contorno de las sombras" },
	{ "Hard", "Nettes", "Hart", "Nette", "Duras" },
	{ "Soft Lite", "Douces, légères", "Weich, einfach", "Morbide, leggere", "Difuminadas, ligeras" },
	{ "Soft", "Douces", "Weich", "Morbide", "Difuminadas" },
	{ "Fog Detail", "Détail du brouillard", "Nebeldetails", "Dettaglio nebbia", "Detalle de niebla" },
	{ "Adjust fog rendering resolution", "Ajuster la résolution du brouillard", "Auflösung des Nebels anpassen",
	  "Regola la risoluzione della nebbia", "Ajustar la resolución de la niebla" },
	{ "High", "Élevé", "Hoch", "Alto", "Alto" },
	{ "Medium", "Moyen", "Mittel", "Medio", "Medio" },
	{ "Low", "Faible", "Niedrig", "Basso", "Bajo" },
	{ "Indoor Fog", "Brouillard intérieur", "Nebel in Räumen", "Nebbia interna", "Niebla interior" },
	{ "Enable drifting fog in indoor areas", "Activer brouillard mouvant en intérieur", "Ziehenden Nebel in Innenräumen anzeigen",
	  "Attiva nebbia in movimento negli interni", "Activar la niebla en movimiento en interiores" },
	{ "Off", "Désactivé", "Aus", "No", "No" },
	{ "On", "Activé", "An", "Sì", "Sí" },
	{ "Complex", "Complexe", "Komplex", "Complessa", "Compleja" },
	{ "Water Effects", "Effets d'eau", "Wassereffekte", "Effetti dell'acqua", "Efectos de agua" },
	{ "Set water visuals in flooded areas", "Régler aspect de l'eau", "Darstellung des Wassers einstellen",
	  "Imposta aspetto dell'acqua", "Cambiar el aspecto del agua" },
	{ "Simple", "Simples", "Einfach", "Semplici", "Simples" },
	{ "Original", "Original", "Original", "Originale", "Original" },
	{ "Texture Filter", "Filtre des textures", "Texturfilter", "Filtro texture", "Filtro de texturas" },
	{ "Set texture filtering", "Régler filtrage des textures", "Texturfilterung einstellen",
	  "Imposta filtro delle texture", "Ajustar el filtrado de texturas" },
	{ "Bilinear", "Bilinéaire", "Bilinear", "Bilineare", "Bilineal" },
	{ "Trilinear", "Trilinéaire", "Trilinear", "Trilineare", "Trilineal" },
	{ "Gunshot Light", "Lueur des tirs", "Mündungslicht", "Luce degli spari", "Luz de disparos" },
	{ "Enable light from gunshots", "Activer lueur des tirs", "Lichtschein von Schüssen anzeigen",
	  "Attiva luce degli spari", "Activar la luz de los disparos" },
	// Extra Options
	{ "Camera", "Caméra", "Kamera", "Telecamera", "Cámara" },
	{ "Set gameplay camera", "Choisir caméra de jeu", "Spielkamera wählen",
	  "Seleziona telecamera di gioco", "Seleccionar la cámara del juego" },
	{ "Behind", "De dos", "Von hinten", "Di spalle", "Detrás" },
	{ "Camera Speed", "Vitesse caméra", "Kameratempo", "Velocità telecamera", "Velocidad de cámara" },
	{ "Set camera movement speed", "Régler vitesse de la caméra", "Kamerageschwindigkeit einstellen",
	  "Imposta velocità della telecamera", "Ajustar la velocidad de la cámara" },
	{ "Heavy Attack", "Attaque forte", "Schwerer Angriff", "Attacco pesante", "Ataque fuerte" },
	{ "Set behavior of light and heavy attacks", "Régler attaques légères et fortes", "Leichte und schwere Angriffe einstellen",
	  "Imposta attacchi leggeri e pesanti", "Cambiar los ataques ligeros y fuertes" },
	{ "Hold {ACT}", "Maintenir {ACT}", "{ACT} halten", "Tieni {ACT}", "Mantener {ACT}" },
	{ "Infinite Stamina", "Endurance infinie", "Endlose Ausdauer", "Resistenza infinita", "Resistencia infinita" },
	{ "Enable running without tiring", "Courir sans se fatiguer", "Rennen ohne zu ermüden",
	  "Attiva corsa senza stancarsi", "Correr sin cansarse" },
	{ "Infinite Ammo", "Munitions infinies", "Endlose Munition", "Munizioni infinite", "Munición infinita" },
	{ "Enable shooting without using ammo", "Tirer sans utiliser de munitions", "Schießen ohne Munitionsverbrauch",
	  "Attiva spari senza consumare munizioni", "Disparar sin gastar munición" },
	{ "Debug", "Debug", "Debug", "Debug", "Debug" },
	{ "View test options and logs", "Afficher options de test (en anglais)", "Testoptionen ansehen (englisch)",
	  "Visualizza opzioni di prova (in inglese)", "Ver opciones de prueba (en inglés)" },
	// the first run (setup.c)
	{ "The PC's own shots, framed for each room.", "Les plans d'origine, propres à chaque pièce.",
	  "Die Originaleinstellungen, für jeden Raum gewählt.", "Le inquadrature originali, scelte per ogni stanza.",
	  "Los planos originales, elegidos para cada sala." },
	{ "Follows James. The right stick turns it.", "Suit James. Le stick droit la fait tourner.",
	  "Folgt James. Der rechte Stick dreht sie.", "Segue James. La levetta destra la ruota.",
	  "Sigue a James. El joystick derecho la gira." },
	{ "Left and right turn James. Up walks, down backs away.",
	  "Gauche et droite font tourner James. Haut avance, bas recule.",
	  "Links und rechts drehen James. Hoch geht vor, runter zurück.",
	  "Sinistra e destra girano James. Su avanza, giù indietreggia.",
	  "Izquierda y derecha giran a James. Arriba avanza, abajo retrocede." },
	{ "Push the way you want James to go.", "Poussez dans la direction où James doit aller.",
	  "Drücke in die Richtung, in die James gehen soll.", "Spingi nella direzione in cui James deve andare.",
	  "Empuja hacia donde quieras que vaya James." },
	{ "Controls", "Commandes", "Steuerung", "Comandi", "Controles" },
	{ "Move", "Se déplacer", "Bewegen", "Muoversi", "Moverse" },
	{ "Check, pick up", "Examiner, prendre", "Ansehen, nehmen", "Esaminare, prendere", "Examinar, recoger" },
	{ "Aim", "Viser", "Zielen", "Mirare", "Apuntar" },
	{ "Attack while aiming", "Attaquer en visant", "Angriff beim Zielen", "Attaccare mirando", "Atacar al apuntar" },
	{ "Run", "Courir", "Rennen", "Correre", "Correr" },
	{ "Quick turn", "Demi-tour", "Schnelle Drehung", "Mezzo giro", "Media vuelta" },
	{ "Quick turn:", "Demi-tour :", "Schnelle Drehung:", "Mezzo giro:", "Media vuelta:" },
	{ "Flashlight", "Lampe", "Taschenlampe", "Torcia", "Linterna" },
	{ "Items", "Inventaire", "Inventar", "Inventario", "Inventario" },
	{ "Map", "Carte", "Karte", "Mappa", "Mapa" },
	{ "Next weapon", "Arme suivante", "Nächste Waffe", "Arma successiva", "Arma siguiente" },
	{ "Pause", "Pause", "Pause", "Pausa", "Pausa" },
	{ "Every button can be changed in Control Options.", "Chaque bouton peut être changé dans les options.",
	  "Alle Tasten lassen sich in den Optionen ändern.", "Ogni tasto si può cambiare nelle opzioni.",
	  "Todos los botones se pueden cambiar en las opciones." },
	// the buttons (controls.c), as the console's own texts name them
	{ "Press a button", "Appuyez sur un bouton", "Taste drücken", "Premi un tasto", "Pulsa un botón" },
	{ "Left stick", "Stick gauche", "Linker Stick", "Levetta sinistra", "Joystick izquierdo" },
	{ "Cross", "Croix", "Kreuz", "Croce", "X" },
	{ "Circle", "Rond", "Kreis", "Cerchio", "Círculo" },
	{ "Triangle", "Triangle", "Dreieck", "Triangolo", "Triángulo" },
	{ "Square", "Carré", "Quadrat", "Quadrato", "Cuadrado" },
	{ "Up", "Haut", "Oben", "Su", "Arriba" },
	{ "Down", "Bas", "Unten", "Giù", "Abajo" },
	{ "Left", "Gauche", "Links", "Sinistra", "Izquierda" },
	{ "Right", "Droite", "Rechts", "Destra", "Derecha" },
	{ "R-Stick up", "Stick D haut", "R-Stick oben", "Levetta D su", "Joystick D arriba" },
	{ "R-Stick down", "Stick D bas", "R-Stick unten", "Levetta D giù", "Joystick D abajo" },
	{ "R-Stick left", "Stick D gauche", "R-Stick links", "Levetta D sinistra", "Joystick D izquierda" },
	{ "R-Stick right", "Stick D droite", "R-Stick rechts", "Levetta D destra", "Joystick D derecha" },
};
#define N_T ((int)(sizeof T / sizeof *T))
#define MAX_TEXT 80

const char* opt_text(const char* en)
{
	// the pack's texts are Latin-1, a byte a letter (font.c next_code): turned from UTF-8 at the first use of each
	static char s_text[N_T][MAX_TEXT];
	static u8 s_have[N_T];                 // the language each was made for
	int lang = ev_language();
	if (!en || lang < 2 || lang > 5)
		return en;
	for (int i = 0; i < N_T; i++) {
		if (strcmp(en, T[i][0]))
			continue;
		if (s_have[i] != lang) {
			const u8* s = (const u8*)T[i][lang - 1];
			int k = 0;
			while (*s && k < MAX_TEXT - 1) {
				bool two = (*s & 0xe0) == 0xc0 && s[1];
				s_text[i][k++] = (char)(two ? (s[0] & 3) << 6 | (s[1] & 0x3f) : *s);
				s += two ? 2 : 1;
			}
			s_text[i][k] = 0;
			s_have[i] = (u8)lang;
		}
		return s_text[i];
	}
	return en;
}
