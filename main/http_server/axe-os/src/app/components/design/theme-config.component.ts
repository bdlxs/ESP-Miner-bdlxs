import { ChangeDetectionStrategy, Component, OnInit, OnDestroy } from '@angular/core';
import { Subject } from 'rxjs';
import { takeUntil } from 'rxjs/operators';
import { LayoutService } from '../../layout/service/app.layout.service';
import { ThemeService } from '../../services/theme.service';

interface ThemeOption {
  name: string;
  primaryColor: string;
  accentColors: {
    [key: string]: string;
  };
}

@Component({
  changeDetection: ChangeDetectionStrategy.Eager,
  standalone: false,
  selector: 'app-theme-config',
  template: `
    <section class="card">
      <h2>Appearance</h2>
      <div class="theme-options" role="group" aria-label="Color scheme">
        <div class="flex align-items-center gap-2">
          <p-radiobutton name="colorScheme" [value]="'dark'" [(ngModel)]="selectedScheme"
            (onClick)="changeColorScheme('dark')" inputId="dark"></p-radiobutton>
          <label for="dark">Dark</label>
        </div>
        <div class="flex align-items-center gap-2">
          <p-radiobutton name="colorScheme" [value]="'light'" [(ngModel)]="selectedScheme"
            (onClick)="changeColorScheme('light')" inputId="light"></p-radiobutton>
          <label for="light">Slate</label>
        </div>
      </div>

      <h3>Accent color</h3>
      <div class="theme-options" role="group" aria-label="Accent color">
        <button *ngFor="let theme of themes" type="button" class="theme-color"
          [attr.aria-pressed]="theme.primaryColor === currentColor" (click)="changeTheme(theme)">
          <span class="theme-swatch" [style.backgroundColor]="theme.primaryColor" aria-hidden="true">
            <i *ngIf="theme.primaryColor === currentColor" class="pi pi-check"></i>
          </span>
          {{ theme.name }}
        </button>
      </div>
    </section>
  `,
  styleUrls: ['./design-component.scss']
})
export class ThemeConfigComponent implements OnInit {
  selectedScheme: string;
  currentColor: string = '';
  themes: ThemeOption[] = [
    {
      name: 'Amber',
      primaryColor: '#FFAC46',
      accentColors: {
        '--primary-color': '#FFAC46',
        '--primary-color-text': '#16100B',
        '--highlight-bg': '#FFAC46',
        '--highlight-text-color': '#16100B',
        '--focus-ring': '0 0 0 0.2rem rgba(255,172,70,0.2)',
        // PrimeNG Slider
        '--slider-bg': '#dee2e6',
        '--slider-range-bg': '#FFAC46',
        '--slider-handle-bg': '#FFAC46',
        // Progress Bar
        '--progressbar-bg': '#dee2e6',
        '--progressbar-value-bg': '#FFAC46',
        // PrimeNG Checkbox
        '--checkbox-border': '#FFAC46',
        '--checkbox-bg': '#FFAC46',
        '--checkbox-hover-bg': '#FFC177',
        // PrimeNG Button
        '--button-bg': '#FFAC46',
        '--button-hover-bg': '#FFC177',
        '--button-focus-shadow': '0 0 0 2px #ffffff, 0 0 0 4px #FFAC46',
        // Toggle button
        '--togglebutton-bg': '#FFAC46',
        '--togglebutton-border': '1px solid #FFAC46',
        '--togglebutton-hover-bg': '#FFC177',
        '--togglebutton-hover-border': '1px solid #FFC177',
        '--togglebutton-text-color': '#16100B'
      }
    },
    {
      name: 'Red',
      primaryColor: '#F80421',
      accentColors: {
        '--primary-color': '#F80421',
        '--primary-color-text': '#ffffff',
        '--highlight-bg': '#F80421',
        '--highlight-text-color': '#ffffff',
        '--focus-ring': '0 0 0 0.2rem rgba(255,64,50,0.2)',
        // PrimeNG Slider
        '--slider-bg': '#dee2e6',
        '--slider-range-bg': '#F80421',
        '--slider-handle-bg': '#F80421',
        // Progress Bar
        '--progressbar-bg': '#dee2e6',
        '--progressbar-value-bg': '#F80421',
        // PrimeNG Checkbox
        '--checkbox-border': '#F80421',
        '--checkbox-bg': '#F80421',
        '--checkbox-hover-bg': '#e63c2e',
        // PrimeNG Button
        '--button-bg': '#F80421',
        '--button-hover-bg': '#e63c2e',
        '--button-focus-shadow': '0 0 0 2px #ffffff, 0 0 0 4px #F80421',
        // Toggle button
        '--togglebutton-bg': '#F80421',
        '--togglebutton-border': '1px solid #F80421',
        '--togglebutton-hover-bg': '#e63c2e',
        '--togglebutton-hover-border': '1px solid #e63c2e',
        '--togglebutton-text-color': '#ffffff'
      }
    },
    {
      name: 'Blue',
      primaryColor: '#2196f3',
      accentColors: {
        '--primary-color': '#2196f3',
        '--primary-color-text': '#ffffff',
        '--highlight-bg': '#2196f3',
        '--highlight-text-color': '#ffffff',
        '--focus-ring': '0 0 0 0.2rem rgba(33,150,243,0.2)',
        // PrimeNG Slider
        '--slider-bg': '#dee2e6',
        '--slider-range-bg': '#2196f3',
        '--slider-handle-bg': '#2196f3',
        // Progress Bar
        '--progressbar-bg': '#dee2e6',
        '--progressbar-value-bg': '#2196f3',
        // PrimeNG Checkbox
        '--checkbox-border': '#2196f3',
        '--checkbox-bg': '#2196f3',
        '--checkbox-hover-bg': '#1e88e5',
        // PrimeNG Button
        '--button-bg': '#2196f3',
        '--button-hover-bg': '#1e88e5',
        '--button-focus-shadow': '0 0 0 2px #ffffff, 0 0 0 4px #2196f3',
        // Toggle button
        '--togglebutton-bg': '#2196f3',
        '--togglebutton-border': '1px solid #2196f3',
        '--togglebutton-hover-bg': '#1e88e5',
        '--togglebutton-hover-border': '1px solid #1e88e5',
        '--togglebutton-text-color': '#ffffff'
      }
    },
    {
      name: 'Green',
      primaryColor: '#4caf50',
      accentColors: {
        '--primary-color': '#4caf50',
        '--primary-color-text': '#ffffff',
        '--highlight-bg': '#4caf50',
        '--highlight-text-color': '#ffffff',
        '--focus-ring': '0 0 0 0.2rem rgba(76,175,80,0.2)',
        // PrimeNG Slider
        '--slider-bg': '#dee2e6',
        '--slider-range-bg': '#4caf50',
        '--slider-handle-bg': '#4caf50',
        // Progress Bar
        '--progressbar-bg': '#dee2e6',
        '--progressbar-value-bg': '#4caf50',
        // PrimeNG Checkbox
        '--checkbox-border': '#4caf50',
        '--checkbox-bg': '#4caf50',
        '--checkbox-hover-bg': '#43a047',
        // PrimeNG Button
        '--button-bg': '#4caf50',
        '--button-hover-bg': '#43a047',
        '--button-focus-shadow': '0 0 0 2px #ffffff, 0 0 0 4px #4caf50',
        // Toggle button
        '--togglebutton-bg': '#4caf50',
        '--togglebutton-border': '1px solid #4caf50',
        '--togglebutton-hover-bg': '#43a047',
        '--togglebutton-hover-border': '1px solid #43a047',
        '--togglebutton-text-color': '#ffffff'
      }
    },
    {
      name: 'Purple',
      primaryColor: '#b340fa',
      accentColors: {
        '--primary-color': '#b340fa',
        '--primary-color-text': '#ffffff',
        '--highlight-bg': '#b340fa',
        '--highlight-text-color': '#ffffff',
        '--focus-ring': '0 0 0 0.2rem rgba(156,39,176,0.2)',
        // PrimeNG Slider
        '--slider-bg': '#dee2e6',
        '--slider-range-bg': '#b340fa',
        '--slider-handle-bg': '#b340fa',
        // Progress Bar
        '--progressbar-bg': '#dee2e6',
        '--progressbar-value-bg': '#b340fa',
        // PrimeNG Checkbox
        '--checkbox-border': '#b340fa',
        '--checkbox-bg': '#b340fa',
        '--checkbox-hover-bg': '#8e24aa',
        // PrimeNG Button
        '--button-bg': '#b340fa',
        '--button-hover-bg': '#8e24aa',
        '--button-focus-shadow': '0 0 0 2px #ffffff, 0 0 0 4px #b340fa',
        // Toggle button
        '--togglebutton-bg': '#b340fa',
        '--togglebutton-border': '1px solid #b340fa',
        '--togglebutton-hover-bg': '#8e24aa',
        '--togglebutton-hover-border': '1px solid #8e24aa',
        '--togglebutton-text-color': '#ffffff'
      }
    }
  ];

  private destroy$ = new Subject<void>();

  constructor(
    public layoutService: LayoutService,
    private themeService: ThemeService
  ) {
    this.selectedScheme = this.layoutService.config().colorScheme;
  }

  ngOnInit() {
    this.themeService.getThemeSettings()
      .pipe(takeUntil(this.destroy$))
      .subscribe({
        next: (settings) => {
          if (settings) {
            if (settings.colorScheme) {
              this.selectedScheme = settings.colorScheme;
            }
            if (settings.accentColors) {
              this.applyThemeColors(settings.accentColors);
              this.currentColor = settings.accentColors['--primary-color'];
            }
          }
        },
        error: (error) => console.error('Error loading theme settings:', error)
      });
  }

  ngOnDestroy() {
    this.destroy$.next();
    this.destroy$.complete();
  }

  private applyThemeColors(colors: { [key: string]: string }) {
    Object.entries(colors).forEach(([key, value]) => {
      document.documentElement.style.setProperty(key, value);
    });
  }

  changeColorScheme(scheme: string) {
    this.selectedScheme = scheme;
    const config = { ...this.layoutService.config() };
    config.colorScheme = scheme;
    this.layoutService.config.set(config);

    this.themeService.saveThemeSettings({ colorScheme: scheme })
      .pipe(takeUntil(this.destroy$))
      .subscribe({
        error: (error) => console.error('Error saving theme settings:', error)
      });
  }

  changeTheme(theme: ThemeOption) {
    this.applyThemeColors(theme.accentColors);
    this.currentColor = theme.primaryColor;

    this.themeService.saveThemeSettings({
      colorScheme: this.selectedScheme,
      accentColors: theme.accentColors
    }).pipe(takeUntil(this.destroy$))
      .subscribe({
        error: (error) => console.error('Error saving theme settings:', error)
      });
  }
}
