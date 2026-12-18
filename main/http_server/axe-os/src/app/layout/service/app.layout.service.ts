import { Injectable, effect, signal } from '@angular/core';
import { takeUntilDestroyed } from '@angular/core/rxjs-interop';
import { BehaviorSubject, Subject } from 'rxjs';
import { ThemeService } from '../../services/theme.service';
import { LocalStorageService } from '../../local-storage.service';

const STATIC_MENU_DESKTOP_INACTIVE = 'STATIC_MENU_DESKTOP_INACTIVE'

export interface AppConfig {
    inputStyle: string;
    colorScheme: string;
    ripple: boolean;
    menuMode: string;
    scale: number;
}

interface LayoutState {
    staticMenuDesktopInactive: boolean;
    overlayMenuActive: boolean;
    profileSidebarVisible: boolean;
    configSidebarVisible: boolean;
    staticMenuMobileActive: boolean;
    menuHoverActive: boolean;
}

@Injectable({
    providedIn: 'root',
})
export class LayoutService {
    private darkTheme = {
        '--surface-a': '#16191E',  // Darker navy
        '--surface-b': '#0D0F12',  // Very dark navy (from image)
        '--surface-c': 'rgba(255,255,255,0.03)',
        '--surface-d': '#2A2E35',  // Slightly lighter navy
        '--surface-e': '#16191E',
        '--surface-f': '#16191E',
        '--surface-ground': '#0D0F12',
        '--surface-section': '#0D0F12',
        '--surface-card': '#16191E',
        '--surface-overlay': '#16191E',
        '--surface-border': '#2A2E35',
        '--surface-hover': 'rgba(255,255,255,0.03)',
        '--text-color': '#F4F5F7',
        '--text-color-secondary': '#A4ACB9',
        '--maskbg': 'rgba(0,0,0,0.4)'
    };

    private lightTheme = {
        '--surface-a': '#1a2632',  // Lighter navy for main background
        '--surface-b': '#243447',  // Medium navy for secondary background
        '--surface-c': 'rgba(255,255,255,0.03)',
        '--surface-d': '#2f4562',  // Light navy for borders
        '--surface-e': '#1a2632',
        '--surface-f': '#1a2632',
        '--surface-ground': '#243447',
        '--surface-section': '#1a2632',
        '--surface-card': '#1a2632',
        '--surface-overlay': '#1a2632',
        '--surface-border': '#2f4562',
        '--surface-hover': 'rgba(255,255,255,0.03)',
        '--text-color': 'rgba(255, 255, 255, 0.9)',  // Slightly brighter text
        '--text-color-secondary': 'rgba(255, 255, 255, 0.7)',  // Brighter secondary text
        '--maskbg': 'rgba(0,0,0,0.2)'
    };

    _config: AppConfig = {
        ripple: false,
        inputStyle: 'outlined',
        menuMode: 'static',
        colorScheme: 'dark',
        scale: 14,
    };

    config = signal<AppConfig>(this._config);

    state: LayoutState = {
        staticMenuDesktopInactive: false,
        overlayMenuActive: false,
        profileSidebarVisible: false,
        configSidebarVisible: false,
        staticMenuMobileActive: false,
        menuHoverActive: false,
    };

    private overlayOpen = new Subject<any>();
    overlayOpen$ = this.overlayOpen.asObservable();

    private staticMenuDesktopInactive$ = new BehaviorSubject<boolean>(this.state.staticMenuDesktopInactive);
    private accentColors: Record<string, string> = {};

    constructor(
      private themeService: ThemeService,
      private localStorageService: LocalStorageService
    ) {
        // Load saved theme settings from NVS
        this.themeService.getThemeSettings().pipe(takeUntilDestroyed()).subscribe(
            settings => {
                if (settings) {
                    this._config = {
                        ...this.config(),
                        colorScheme: settings.colorScheme,
                    };
                    // Apply accent colors if they exist
                    if (settings.accentColors) {
                        this.accentColors = { ...settings.accentColors };
                    }
                } else {
                    // Save default amber dark theme if no settings exist
                    this.themeService.saveThemeSettings({
                        colorScheme: 'dark',
                        accentColors: {
                            '--primary-color': '#FFAC46',
                            '--primary-color-text': '#16100B',
                            '--highlight-bg': '#FFAC46',
                            '--highlight-text-color': '#16100B',
                            '--focus-ring': '0 0 0 0.2rem rgba(255,172,70,0.2)',
                            '--slider-bg': '#dee2e6',
                            '--slider-range-bg': '#FFAC46',
                            '--slider-handle-bg': '#FFAC46',
                            '--progressbar-bg': '#dee2e6',
                            '--progressbar-value-bg': '#FFAC46',
                            '--checkbox-border': '#FFAC46',
                            '--checkbox-bg': '#FFAC46',
                            '--checkbox-hover-bg': '#FFC177',
                            '--button-bg': '#FFAC46',
                            '--button-hover-bg': '#FFC177',
                            '--button-focus-shadow': '0 0 0 2px #ffffff, 0 0 0 4px #FFAC46',
                            '--togglebutton-bg': '#FFAC46',
                            '--togglebutton-border': '1px solid #FFAC46',
                            '--togglebutton-hover-bg': '#FFC177',
                            '--togglebutton-hover-border': '1px solid #FFC177',
                            '--togglebutton-text-color': '#16100B'
                        }
                    }).subscribe();
                }
                // Update signal with config
                this.config.set(this._config);
                // Apply initial theme
                this.changeTheme();
            },
            error => {
                console.error('Error loading theme settings:', error);
                // Use default theme on error
                this.config.set(this._config);
                this.changeTheme();
            }
        );

        effect(() => {
            const config = this.config();
            this.changeTheme();
            this.changeScale(config.scale);
            this.handleStaticMenuDesktopInactivity();
        });
    }

    onMenuToggle() {
        if (this.isOverlay()) {
            this.state.overlayMenuActive = !this.state.overlayMenuActive;
            if (this.state.overlayMenuActive) {
                this.overlayOpen.next(null);
            }
        }

        if (this.isDesktop()) {
            this.state.staticMenuDesktopInactive =
                !this.state.staticMenuDesktopInactive;

            this.localStorageService.setBool(STATIC_MENU_DESKTOP_INACTIVE, this.state.staticMenuDesktopInactive);
            this.staticMenuDesktopInactive$.next(this.state.staticMenuDesktopInactive);
        } else {
            this.state.staticMenuMobileActive =
                !this.state.staticMenuMobileActive;

            if (this.state.staticMenuMobileActive) {
                this.overlayOpen.next(null);
            }
        }
    }

    showProfileSidebar() {
        this.state.profileSidebarVisible = !this.state.profileSidebarVisible;
        if (this.state.profileSidebarVisible) {
            this.overlayOpen.next(null);
        }
    }

    showConfigSidebar() {
        this.state.configSidebarVisible = true;
    }

    isOverlay() {
        return this.config().menuMode === 'overlay';
    }

    isDesktop() {
        return window.innerWidth > 991;
    }

    isMobile() {
        return !this.isDesktop();
    }

    changeTheme() {
        const config = this.config();

        // Both AxeOS palettes use dark backgrounds. Match the component theme
        // and PrimeFlex text utilities to those backgrounds.
        document.documentElement.classList.add('app-dark');

        // Apply light/dark theme variables
        const themeVars = config.colorScheme === 'light' ? this.lightTheme : this.darkTheme;
        Object.entries(themeVars).forEach(([key, value]) => {
            document.documentElement.style.setProperty(key, value);
        });

        Object.entries(this.accentColors).forEach(([key, value]) => {
            document.documentElement.style.setProperty(key, value);
        });
    }

    changeScale(value: number) {
        document.documentElement.style.fontSize = `${value}px`;
    }

    handleStaticMenuDesktopInactivity() {
        if (!this.isDesktop()) {
            return;
        }

        this.state.staticMenuDesktopInactive = this.localStorageService.getBool(STATIC_MENU_DESKTOP_INACTIVE);
        this.staticMenuDesktopInactive$.next(this.state.staticMenuDesktopInactive);
    }

    getStaticMenuDesktopInactive$() {
      return this.staticMenuDesktopInactive$.asObservable();
    }
}
