import { ChangeDetectionStrategy, Component } from '@angular/core';

@Component({
  changeDetection: ChangeDetectionStrategy.Eager,
  standalone: false,
  selector: 'app-settings',
  templateUrl: './settings.component.html',
})
export class SettingsComponent {}
